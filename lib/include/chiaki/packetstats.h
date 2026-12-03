// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL

#ifndef CHIAKI_PACKETSTATS_H
#define CHIAKI_PACKETSTATS_H

#include "thread.h"
#include "seqnum.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct chiaki_packet_stats_t
{
	ChiakiMutex mutex;

	// For generations of packets, i.e. where we know the number of expected packets per generation
	uint64_t gen_received;
	uint64_t gen_lost;
	uint64_t video_source_lost;
	uint64_t video_parity_lost;
	uint64_t video_source_recovered;

	// For sequential packets, i.e. where packets are identified by a sequence number
	ChiakiSeqNum16 seq_min; // sequence number that was max at the last reset
	ChiakiSeqNum16 seq_max; // currently maximal sequence number
	uint64_t seq_received; // total received packets since the last reset
	
	bool seq_initialized;
	uint64_t seq_seen_mask;
	
	uint64_t seq_duplicates;
	uint64_t seq_reordered;
	uint64_t seq_too_old;
} ChiakiPacketStats;

CHIAKI_EXPORT ChiakiErrorCode chiaki_packet_stats_init(ChiakiPacketStats *stats);
CHIAKI_EXPORT void chiaki_packet_stats_fini(ChiakiPacketStats *stats);
CHIAKI_EXPORT void chiaki_packet_stats_reset(ChiakiPacketStats *stats);
CHIAKI_EXPORT void chiaki_packet_stats_push_generation(ChiakiPacketStats *stats, uint64_t received, uint64_t lost);
/* All counts describe actual wire units, not reconstructed data. */
typedef struct chiaki_packet_stats_snapshot_t
{
	uint64_t received;
	uint64_t lost;
	uint64_t video_source_lost;
	uint64_t video_parity_lost;
	uint64_t video_source_recovered;
} ChiakiPacketStatsSnapshot;

CHIAKI_EXPORT void chiaki_packet_stats_push_video_generation(ChiakiPacketStats *stats,
	uint64_t source_received, uint64_t source_lost, uint64_t parity_received,
	uint64_t parity_lost, uint64_t source_recovered);
CHIAKI_EXPORT void chiaki_packet_stats_get_snapshot(ChiakiPacketStats *stats, bool reset, ChiakiPacketStatsSnapshot *snapshot);
CHIAKI_EXPORT double chiaki_packet_stats_weighted_loss(const ChiakiPacketStatsSnapshot *snapshot, unsigned int recovered_weight);

CHIAKI_EXPORT void chiaki_packet_stats_push_seq(ChiakiPacketStats *stats, ChiakiSeqNum16 seq_num);
CHIAKI_EXPORT void chiaki_packet_stats_get(ChiakiPacketStats *stats, bool reset, uint64_t *received, uint64_t *lost);

#ifdef __cplusplus
}
#endif

#endif // CHIAKI_PACKETSTATS_H
