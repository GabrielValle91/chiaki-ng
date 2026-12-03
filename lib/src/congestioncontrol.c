// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL

#include <chiaki/congestioncontrol.h>
#include <stdint.h>
#include <math.h>
#include <stdlib.h>
#include <chiaki/time.h>
#define CONGESTION_CONTROL_INTERVAL_MS 200


static void *congestion_control_thread_func(void *user)
{
    ChiakiCongestionControl *control = user;

    chiaki_thread_set_affinity(
        CHIAKI_THREAD_NAME_CONGESTION);

    ChiakiErrorCode err =
        chiaki_bool_pred_cond_lock(&control->stop_cond);

    if(err != CHIAKI_ERR_SUCCESS)
        return NULL;
	
	uint64_t last_report_us =
	    chiaki_time_now_monotonic_us();
	
	uint64_t report_count = 0;
	uint64_t send_failures = 0;
	
	uint64_t window_received = 0;
	uint64_t window_lost = 0;
	uint64_t window_recovered = 0;
	uint64_t window_source_lost = 0;
	uint64_t window_parity_lost = 0;
	double window_effective_lost = 0.0;
	uint64_t window_wire_lost = 0;
	unsigned int recovered_weight = 25;
	const char *weight_env = getenv("CHIAKI_B3_RECOVERED_WEIGHT");
	if(weight_env && *weight_env)
	{
		char *end = NULL;
		long value = strtol(weight_env, &end, 10);
		if(end != weight_env && *end == '\0' && value >= 0 && value <= 100)
			recovered_weight = (unsigned int)value;
		else
			CHIAKI_LOGW(control->takion->log, "BUILD_B3: invalid recovered weight; using 25");
	}
	CHIAKI_LOGI(control->takion->log, "BUILD_B3_CONFIG: recovered_weight=%u parity_weight=100 interval_ms=200", recovered_weight);
	
	uint64_t max_interval_us = 0;
    
	while(true)
    {
        err = chiaki_bool_pred_cond_timedwait(
            &control->stop_cond,
            CONGESTION_CONTROL_INTERVAL_MS);

        if(err != CHIAKI_ERR_TIMEOUT)
            break;

		uint64_t now_us =
		    chiaki_time_now_monotonic_us();

		uint64_t interval_us =
		    now_us - last_report_us;
		
		last_report_us = now_us;
		
		if(interval_us > max_interval_us)
		    max_interval_us = interval_us;
		
		if(interval_us > 250000)
		{
		    CHIAKI_LOGW(control->takion->log,
		        "BUILD_B_FEEDBACK_DELAY: "
		        "interval_us=%llu",
		        (unsigned long long)interval_us);
		}

        uint64_t raw_received = 0;
        uint64_t raw_lost = 0;

        ChiakiPacketStatsSnapshot snapshot;
        chiaki_packet_stats_get_snapshot(control->stats, true, &snapshot);
        raw_received = snapshot.received;
        raw_lost = snapshot.lost;
        double effective_lost = chiaki_packet_stats_weighted_loss(&snapshot, recovered_weight);
        window_recovered += snapshot.video_source_recovered;
        window_source_lost += snapshot.video_source_lost;
        window_parity_lost += snapshot.video_parity_lost;
        window_effective_lost += effective_lost;

		window_received += raw_received;
		window_lost += raw_lost;
		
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

        double reported_loss = total > 0.0 ? effective_lost / total : 0.0;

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
           measured_loss <= max_loss && effective_lost == (double)raw_lost)
        {
            report_received = (uint32_t)raw_received;
            report_lost = (uint32_t)raw_lost;
        }

        ChiakiTakionCongestionPacket packet = { 0 };

        packet.received = (uint16_t)report_received;
        packet.lost = (uint16_t)report_lost;

        window_wire_lost += report_lost;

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
            CHIAKI_LOGI(control->takion->log,
                "BUILD_B3_FEC_FEEDBACK: raw_lost=%llu source_lost=%llu parity_lost=%llu recovered=%llu effective_lost=%.2f wire_lost=%u",
                (unsigned long long)raw_lost, (unsigned long long)snapshot.video_source_lost,
                (unsigned long long)snapshot.video_parity_lost, (unsigned long long)snapshot.video_source_recovered,
                effective_lost, (unsigned int)packet.lost);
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

        // chiaki_takion_send_congestion(
        //     control->takion,
        //     &packet);
		ChiakiErrorCode send_err =
		    chiaki_takion_send_congestion(
		        control->takion, &packet);
		
		if(send_err != CHIAKI_ERR_SUCCESS)
		{
		    send_failures++;
		
		    CHIAKI_LOGW(control->takion->log,
		        "BUILD_B_FEEDBACK_SEND_FAILED: "
		        "error=%s failures=%llu",
		        chiaki_error_string(send_err),
		        (unsigned long long)send_failures);
		}
		
		report_count++;

		if(report_count % 25 == 0)
		{
		    double total =
		        (double)window_received +
		        (double)window_lost;
		
		    double loss_pct = total > 0.0
		        ? 100.0 * (double)window_lost / total
		        : 0.0;
		
		    CHIAKI_LOGI(control->takion->log,
		        "BUILD_B_FEEDBACK_SUMMARY: "
		        "reports=%llu received=%llu lost=%llu "
		        "loss_pct=%.4f max_interval_ms=%.3f "
		        "send_failures=%llu",
		        (unsigned long long)report_count,
		        (unsigned long long)window_received,
		        (unsigned long long)window_lost,
		        loss_pct,
		        max_interval_us / 1000.0,
		        (unsigned long long)send_failures);
		
		    CHIAKI_LOGI(control->takion->log,
		        "BUILD_B3_FEC_SUMMARY: reports=%llu raw_lost=%llu source_lost=%llu parity_lost=%llu recovered=%llu effective_lost=%.2f wire_lost=%llu",
		        (unsigned long long)report_count, (unsigned long long)window_lost,
		        (unsigned long long)window_source_lost, (unsigned long long)window_parity_lost,
		        (unsigned long long)window_recovered, window_effective_lost, (unsigned long long)window_wire_lost);
		    window_recovered = 0;
		    window_source_lost = 0;
		    window_parity_lost = 0;
		    window_effective_lost = 0.0;
		    window_wire_lost = 0;
		    window_received = 0;
		    window_lost = 0;
		    max_interval_us = 0;
		}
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
