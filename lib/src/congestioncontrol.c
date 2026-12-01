// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL

#include <chiaki/congestioncontrol.h>
#include <stdint.h>
#include <math.h>
#define CONGESTION_CONTROL_INTERVAL_MS 200

// static void *congestion_control_thread_func(void *user)
// {
// 	ChiakiCongestionControl *control = user;
// 	chiaki_thread_set_affinity(CHIAKI_THREAD_NAME_CONGESTION);

// 	ChiakiErrorCode err = chiaki_bool_pred_cond_lock(&control->stop_cond);
// 	if(err != CHIAKI_ERR_SUCCESS)
// 		return NULL;

// 	while(true)
// 	{
// 		err = chiaki_bool_pred_cond_timedwait(&control->stop_cond, CONGESTION_CONTROL_INTERVAL_MS);
// 		if(err != CHIAKI_ERR_TIMEOUT)
// 			break;

// 		uint64_t received;
// 		uint64_t lost;
// 		chiaki_packet_stats_get(control->stats, true, &received, &lost);
// 		ChiakiTakionCongestionPacket packet = { 0 };
// 		uint64_t total = received + lost;
// 		control->packet_loss = total > 0 ? (double)lost / total : 0;
// 		if(control->packet_loss > control->packet_loss_max)
// 		{
// 			CHIAKI_LOGD(control->takion->log, "Clamping reported packet loss: measured=%.1f%% reported_max=%.1f%%",
// 				control->packet_loss * 100.0, control->packet_loss_max * 100.0);
// 			lost = total * control->packet_loss_max;
// 			received = total - lost;
// 		}
// 		packet.received = (uint16_t)received;
// 		packet.lost = (uint16_t)lost;
// 		CHIAKI_LOGV(control->takion->log, "Sending Congestion Control Packet, received: %u, lost: %u",
// 			(unsigned int)packet.received, (unsigned int)packet.lost);
// 		chiaki_takion_send_congestion(control->takion, &packet);
// 	}

// 	chiaki_bool_pred_cond_unlock(&control->stop_cond);
// 	return NULL;
// }


static void *congestion_control_thread_func(void *user)
{
    ChiakiCongestionControl *control = user;

    chiaki_thread_set_affinity(
        CHIAKI_THREAD_NAME_CONGESTION);

    ChiakiErrorCode err =
        chiaki_bool_pred_cond_lock(&control->stop_cond);

    if(err != CHIAKI_ERR_SUCCESS)
        return NULL;

    while(true)
    {
        err = chiaki_bool_pred_cond_timedwait(
            &control->stop_cond,
            CONGESTION_CONTROL_INTERVAL_MS);

        if(err != CHIAKI_ERR_TIMEOUT)
            break;

        uint64_t raw_received = 0;
        uint64_t raw_lost = 0;

        chiaki_packet_stats_get(
            control->stats,
            true,
            &raw_received,
            &raw_lost);

        /*
         * Convert before addition to avoid overflowing
         * a uint64_t total if either counter is invalid.
         */
        double total =
            (double)raw_received + (double)raw_lost;

        double measured_loss =
            total > 0.0
                ? (double)raw_lost / total
                : 0.0;

        control->packet_loss = measured_loss;

        /*
         * Validate the configured packet loss limit.
         * Invalid settings fall back to unrestricted
         * reporting rather than hiding genuine loss.
         */
        double max_loss = control->packet_loss_max;

        if(!isfinite(max_loss))
            max_loss = 1.0;
        else if(max_loss < 0.0)
            max_loss = 0.0;
        else if(max_loss > 1.0)
            max_loss = 1.0;

        double reported_loss = measured_loss;

        if(reported_loss > max_loss)
        {
            CHIAKI_LOGD(
                control->takion->log,
                "Clamping reported packet loss: "
                "measured=%.1f%% reported_max=%.1f%%",
                measured_loss * 100.0,
                max_loss * 100.0);

            reported_loss = max_loss;
        }

        /*
         * Both wire-format counters are uint16_t.
         * Scale oversized reports before narrowing.
         */
        uint32_t report_total =
            total > (double)UINT16_MAX
                ? UINT16_MAX
                : (uint32_t)total;

        uint32_t report_lost =
            (uint32_t)(
                (double)report_total * reported_loss);

        if(report_lost > report_total)
            report_lost = report_total;

        uint32_t report_received =
            report_total - report_lost;

        /*
         * Preserve exact counts for ordinary reports
         * when neither limiting nor scaling is needed.
         */
        if(total <= (double)UINT16_MAX &&
           measured_loss <= max_loss)
        {
            report_received = (uint32_t)raw_received;
            report_lost = (uint32_t)raw_lost;
        }

        ChiakiTakionCongestionPacket packet = { 0 };

        packet.received = (uint16_t)report_received;
        packet.lost = (uint16_t)report_lost;

        double transmitted_loss =
            report_total > 0
                ? (double)report_lost / report_total
                : 0.0;

        /*
         * Log unusual events separately so they
         * can be correlated with WLAN monitoring.
         */
        if(total > (double)UINT16_MAX)
        {
            CHIAKI_LOGW(
                control->takion->log,
                "Congestion counters scaled: "
                "raw_received=%llu raw_lost=%llu "
                "reported_received=%u reported_lost=%u",
                (unsigned long long)raw_received,
                (unsigned long long)raw_lost,
                (unsigned int)packet.received,
                (unsigned int)packet.lost);
        }

        if(raw_lost > 0)
        {
            CHIAKI_LOGD(
                control->takion->log,
                "Congestion feedback: "
                "raw_received=%llu raw_lost=%llu "
                "measured_loss=%.4f%% "
                "reported_loss=%.4f%% "
                "reported_received=%u reported_lost=%u",
                (unsigned long long)raw_received,
                (unsigned long long)raw_lost,
                measured_loss * 100.0,
                transmitted_loss * 100.0,
                (unsigned int)packet.received,
                (unsigned int)packet.lost);
        }

        /*
         * Preserve the original log format for
         * compatibility with our Wi-Fi monitor.
         */
        CHIAKI_LOGV(
            control->takion->log,
            "Sending Congestion Control Packet, "
            "received: %u, lost: %u",
            (unsigned int)packet.received,
            (unsigned int)packet.lost);

        chiaki_takion_send_congestion(
            control->takion,
            &packet);
    }

    chiaki_bool_pred_cond_unlock(&control->stop_cond);

    return NULL;
}


CHIAKI_EXPORT ChiakiErrorCode chiaki_congestion_control_start(ChiakiCongestionControl *control, ChiakiTakion *takion, ChiakiPacketStats *stats, double packet_loss_max)
{
	control->takion = takion;
	control->stats = stats;
	control->packet_loss_max = packet_loss_max;
	control->packet_loss = 0;

	ChiakiErrorCode err = chiaki_bool_pred_cond_init(&control->stop_cond);
	if(err != CHIAKI_ERR_SUCCESS)
		return err;

	err = chiaki_thread_create(&control->thread, congestion_control_thread_func, control);
	if(err != CHIAKI_ERR_SUCCESS)
	{
		chiaki_bool_pred_cond_fini(&control->stop_cond);
		return err;
	}

	chiaki_thread_set_name(&control->thread, "Chiaki Congestion Control");

	return CHIAKI_ERR_SUCCESS;
}

CHIAKI_EXPORT ChiakiErrorCode chiaki_congestion_control_stop(ChiakiCongestionControl *control)
{
	ChiakiErrorCode err = chiaki_bool_pred_cond_signal(&control->stop_cond);
	if(err != CHIAKI_ERR_SUCCESS)
		return err;

	err = chiaki_thread_join(&control->thread, NULL);
	if(err != CHIAKI_ERR_SUCCESS)
		return err;
	control->thread.thread = 0;

	return chiaki_bool_pred_cond_fini(&control->stop_cond);
}
