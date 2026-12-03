// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL
#include <munit.h>
#include <chiaki/packetstats.h>
#include <chiaki/frameprocessor.h>
#include <chiaki/fec.h>
#include <string.h>
#include "test_log.h"

static MunitResult test_sequence(const MunitParameter params[], void *user)
{
	ChiakiPacketStats stats;
	ChiakiPacketStatsSnapshot snap;
	munit_assert_int(chiaki_packet_stats_init(&stats), ==, CHIAKI_ERR_SUCCESS);
	chiaki_packet_stats_push_seq(&stats, 65534);
	chiaki_packet_stats_push_seq(&stats, 0);
	chiaki_packet_stats_push_seq(&stats, 65535);
	chiaki_packet_stats_push_seq(&stats, 0);
	chiaki_packet_stats_push_seq(&stats, 1);
	chiaki_packet_stats_get_snapshot(&stats, true, &snap);
	munit_assert(snap.received == 4 && snap.lost == 0);
	chiaki_packet_stats_push_seq(&stats, 3);
	chiaki_packet_stats_get_snapshot(&stats, true, &snap);
	munit_assert(snap.received == 1 && snap.lost == 1);
	chiaki_packet_stats_push_seq(&stats, 2);
	chiaki_packet_stats_push_seq(&stats, 3);
	chiaki_packet_stats_push_seq(&stats, 4);
	chiaki_packet_stats_get_snapshot(&stats, true, &snap);
	munit_assert(snap.received == 1 && snap.lost == 0);
	chiaki_packet_stats_fini(&stats);
	return MUNIT_OK;
}

static MunitResult test_weight(const MunitParameter params[], void *user)
{
	ChiakiPacketStats stats;
	ChiakiPacketStatsSnapshot snap;
	munit_assert_int(chiaki_packet_stats_init(&stats), ==, CHIAKI_ERR_SUCCESS);
	chiaki_packet_stats_push_video_generation(&stats, 18, 2, 4, 1, 2);
	chiaki_packet_stats_push_generation(&stats, 10, 1);
	chiaki_packet_stats_get_snapshot(&stats, false, &snap);
	munit_assert(snap.received == 32 && snap.lost == 4);
	munit_assert(snap.video_source_lost == 2 && snap.video_parity_lost == 1 && snap.video_source_recovered == 2);
	munit_assert(chiaki_packet_stats_weighted_loss(&snap, 25) == 2.5);
	munit_assert(chiaki_packet_stats_weighted_loss(&snap, 100) == 4.0);
	munit_assert(chiaki_packet_stats_weighted_loss(&snap, 0) == 2.0);
	chiaki_packet_stats_get_snapshot(&stats, true, &snap);
	chiaki_packet_stats_get_snapshot(&stats, false, &snap);
	munit_assert(snap.received == 0 && snap.lost == 0 && snap.video_source_recovered == 0);
	chiaki_packet_stats_fini(&stats);
	return MUNIT_OK;
}

static MunitResult test_frame(const MunitParameter params[], void *user)
{
	ChiakiFrameProcessor fp;
	ChiakiPacketStats stats;
	ChiakiPacketStatsSnapshot snap;
	ChiakiTakionAVPacket p = {0};
	uint8_t data[48] = {0};
	memset(data + 2, 0x23, 14);
	memset(data + 18, 0x45, 14);
	munit_assert_int(chiaki_fec_encode(data, 16, 16, 2, 1), ==, CHIAKI_ERR_SUCCESS);
	chiaki_frame_processor_init(&fp, get_test_log());
	munit_assert_int(chiaki_packet_stats_init(&stats), ==, CHIAKI_ERR_SUCCESS);
	p.is_video = true;
	p.units_in_frame_total = 3;
	p.units_in_frame_fec = 1;
	p.data_size = 16;
	p.data = data;
	p.unit_index = 0;
	munit_assert_int(chiaki_frame_processor_alloc_frame(&fp, &p), ==, CHIAKI_ERR_SUCCESS);
	munit_assert_int(chiaki_frame_processor_put_unit(&fp, &p), ==, CHIAKI_ERR_SUCCESS);
	p.unit_index = 2;
	p.data = data + 32;
	munit_assert_int(chiaki_frame_processor_put_unit(&fp, &p), ==, CHIAKI_ERR_SUCCESS);
	uint8_t *frame = NULL;
	size_t frame_size = 0;
	munit_assert_int(chiaki_frame_processor_flush(&fp, &frame, &frame_size), ==, CHIAKI_FRAME_PROCESSOR_FLUSH_RESULT_FEC_SUCCESS);
	munit_assert(frame_size == 28);
	munit_assert(memcmp(frame, data + 2, 14) == 0);
	munit_assert(memcmp(frame + 14, data + 18, 14) == 0);
	chiaki_frame_processor_report_packet_stats(&fp, &stats);
	chiaki_frame_processor_report_packet_stats(&fp, &stats);
	chiaki_packet_stats_get_snapshot(&stats, true, &snap);
	munit_assert(snap.received == 2 && snap.lost == 1 && snap.video_source_recovered == 1);
	// No parity advertised: a complete frame must not create fictitious loss.
	p.units_in_frame_total = 1;
	p.units_in_frame_fec = 0;
	p.unit_index = 0;
	p.data = data;
	munit_assert_int(chiaki_frame_processor_alloc_frame(&fp, &p), ==, CHIAKI_ERR_SUCCESS);
	munit_assert_int(chiaki_frame_processor_put_unit(&fp, &p), ==, CHIAKI_ERR_SUCCESS);
	munit_assert_int(chiaki_frame_processor_flush(&fp, &frame, &frame_size), ==, CHIAKI_FRAME_PROCESSOR_FLUSH_RESULT_SUCCESS);
	chiaki_frame_processor_report_packet_stats(&fp, &stats);
	chiaki_packet_stats_get_snapshot(&stats, true, &snap);
	munit_assert(snap.received == 1 && snap.lost == 0 && snap.video_parity_lost == 0);
	// FEC cannot recover when fewer than k units arrived.
	p.units_in_frame_total = 3;
	p.units_in_frame_fec = 1;
	munit_assert_int(chiaki_frame_processor_alloc_frame(&fp, &p), ==, CHIAKI_ERR_SUCCESS);
	munit_assert_int(chiaki_frame_processor_put_unit(&fp, &p), ==, CHIAKI_ERR_SUCCESS);
	munit_assert_int(chiaki_frame_processor_flush(&fp, &frame, &frame_size), ==, CHIAKI_FRAME_PROCESSOR_FLUSH_RESULT_FEC_FAILED);
	chiaki_frame_processor_report_packet_stats(&fp, &stats);
	chiaki_packet_stats_get_snapshot(&stats, true, &snap);
	munit_assert(snap.received == 1 && snap.lost == 2 && snap.video_source_recovered == 0);
	// Successful FEC followed by actual late source arrival: do not double count.
	munit_assert_int(chiaki_frame_processor_alloc_frame(&fp, &p), ==, CHIAKI_ERR_SUCCESS);
	munit_assert_int(chiaki_frame_processor_put_unit(&fp, &p), ==, CHIAKI_ERR_SUCCESS);
	p.unit_index = 2;
	p.data = data + 32;
	munit_assert_int(chiaki_frame_processor_put_unit(&fp, &p), ==, CHIAKI_ERR_SUCCESS);
	munit_assert_int(chiaki_frame_processor_flush(&fp, &frame, &frame_size), ==, CHIAKI_FRAME_PROCESSOR_FLUSH_RESULT_FEC_SUCCESS);
	p.unit_index = 1;
	p.data = data + 16;
	munit_assert_int(chiaki_frame_processor_put_unit(&fp, &p), ==, CHIAKI_ERR_SUCCESS);
	munit_assert_int(chiaki_frame_processor_put_unit(&fp, &p), !=, CHIAKI_ERR_SUCCESS);
	chiaki_frame_processor_report_packet_stats(&fp, &stats);
	chiaki_packet_stats_get_snapshot(&stats, true, &snap);
	munit_assert(snap.received == 3 && snap.lost == 0 && snap.video_source_recovered == 0);
	// Invalid allocation must never report stale counts.
	p.units_in_frame_total = 1;
	p.units_in_frame_fec = 1;
	munit_assert_int(chiaki_frame_processor_alloc_frame(&fp, &p), !=, CHIAKI_ERR_SUCCESS);
	chiaki_frame_processor_report_packet_stats(&fp, &stats);
	chiaki_packet_stats_get_snapshot(&stats, true, &snap);
	munit_assert(snap.received == 0 && snap.lost == 0);
	chiaki_frame_processor_fini(&fp);
	chiaki_packet_stats_fini(&stats);
	return MUNIT_OK;
}

MunitTest tests_packetstats[] = {
	{ "/sequence", test_sequence, NULL, NULL, MUNIT_TEST_OPTION_NONE, NULL },
	{ "/weight", test_weight, NULL, NULL, MUNIT_TEST_OPTION_NONE, NULL },
	{ "/frame", test_frame, NULL, NULL, MUNIT_TEST_OPTION_NONE, NULL },
	{ NULL, NULL, NULL, NULL, MUNIT_TEST_OPTION_NONE, NULL }
};
