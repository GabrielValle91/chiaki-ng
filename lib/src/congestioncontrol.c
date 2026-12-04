// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL

#include <chiaki/congestioncontrol.h>
#include <stdint.h>
#include <math.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <chiaki/time.h>
#define CONGESTION_CONTROL_INTERVAL_MS 200

/* Experimental cadence only; default preserves B3 wire behavior. */
static unsigned int b4_feedback_interval(ChiakiLog *log)
{
    const char *env = getenv("CHIAKI_B4_INTERVAL_MS");
    if(!env || !*env)
        return CONGESTION_CONTROL_INTERVAL_MS;
    char *end = NULL;
    long value = strtol(env, &end, 10);
    if(end != env && *end == '\0' && (value == 50 || value == 100 || value == 200))
        return (unsigned int)value;
    CHIAKI_LOGW(log, "BUILD_B4: invalid interval; using 200 ms");
    return CONGESTION_CONTROL_INTERVAL_MS;
}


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
	unsigned int interval_ms = b4_feedback_interval(control->takion->log);
	unsigned int summary_reports = 5000 / interval_ms;
    /* File mode polls a local sentinel at most once per second.
     * Missing or unreadable sentinel means normal feedback. */
    const char *loss_mode = getenv("CHIAKI_B5_LOSS_MODE");
    const char *loss_file = getenv("CHIAKI_B5_LOSS_FILE");
    int zero_loss = 0;
    int file_mode = 0;
    if(loss_mode && strcmp(loss_mode, "zero") == 0)
        zero_loss = 1;
    else if(loss_mode && strcmp(loss_mode, "file") == 0 && loss_file && *loss_file)
        file_mode = 1;
    else if(loss_mode && *loss_mode && strcmp(loss_mode, "normal") != 0)
        CHIAKI_LOGW(control->takion->log, "BUILD_B5: invalid mode or missing file path; using normal");
    uint64_t next_loss_poll_us = 0;
    uint64_t window_original_wire_lost = 0;
    uint64_t window_suppressed_reports = 0;
    uint64_t window_zero_reports = 0;
    CHIAKI_LOGI(control->takion->log,
        "BUILD_B5_CONFIG: loss_mode=%s interval_ms=%u initial_zero=%d received_policy=unchanged",
        file_mode ? "file" : zero_loss ? "zero" : "normal", interval_ms, zero_loss);
	uint64_t window_send_us = 0;
	uint64_t window_max_send_us = 0;
	uint64_t window_min_interval_us = UINT64_MAX;
	uint64_t window_interval_sum_us = 0;
	uint64_t window_empty = 0;
	uint64_t window_wire_received = 0;
	CHIAKI_LOGI(control->takion->log, "BUILD_B3_CONFIG: recovered_weight=%u parity_weight=100 interval_ms=%u", recovered_weight, interval_ms);
	CHIAKI_LOGI(control->takion->log, "BUILD_B4_CONFIG: interval_ms=%u summary_reports=%u loss_policy=B3", interval_ms, summary_reports);
	
	uint64_t max_interval_us = 0;
    
	while(true)
    {
        err = chiaki_bool_pred_cond_timedwait(
            &control->stop_cond,
            interval_ms);

        if(err != CHIAKI_ERR_TIMEOUT)
            break;

		uint64_t now_us =
		    chiaki_time_now_monotonic_us();

		uint64_t interval_us =
		    now_us - last_report_us;
		
		last_report_us = now_us;
		
		if(interval_us > max_interval_us)
		    max_interval_us = interval_us;
		
		if(interval_us < window_min_interval_us)
		    window_min_interval_us = interval_us;
		window_interval_sum_us += interval_us;
		if(interval_us > (uint64_t)interval_ms * 1000 + 50000)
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

        if(file_mode && now_us >= next_loss_poll_us)
        {
            next_loss_poll_us = now_us + 1000000;
            FILE *sentinel = fopen(loss_file, "rb");
            int requested_zero = sentinel != NULL;
            if(sentinel)
                fclose(sentinel);
            if(requested_zero != zero_loss)
            {
                zero_loss = requested_zero;
                CHIAKI_LOGI(control->takion->log,
                    "BUILD_B5_MODE_CHANGE: monotonic_us=%llu loss_mode=%s",
                    (unsigned long long)chiaki_time_now_monotonic_us(),
                    zero_loss ? "zero" : "normal");
            }
        }

        /* Preserve B4's computed counters and real measured loss. Only the
         * outgoing lost field changes; do not invent received packets. */
        window_original_wire_lost += report_lost;
        if(zero_loss)
        {
            window_zero_reports++;
            if(report_lost > 0)
            {
                window_suppressed_reports++;
                CHIAKI_LOGI(control->takion->log,
                    "BUILD_B5_LOSS_OVERRIDE: monotonic_us=%llu original_wire_lost=%u transmitted_lost=0 received=%u",
                    (unsigned long long)chiaki_time_now_monotonic_us(),
                    (unsigned int)packet.lost, (unsigned int)packet.received);
            }
            packet.lost = 0;
        }

        window_wire_lost += packet.lost;
        window_wire_received += report_received;
        if(report_total == 0)
            window_empty++;

        uint32_t transmitted_total = (uint32_t)packet.received + (uint32_t)packet.lost;
        double transmitted_loss =
            transmitted_total > 0
                ? (double)packet.lost / transmitted_total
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
		uint64_t send_start_us = chiaki_time_now_monotonic_us();
		ChiakiErrorCode send_err =
		    chiaki_takion_send_congestion(
		        control->takion, &packet);
		uint64_t send_elapsed_us = chiaki_time_now_monotonic_us() - send_start_us;
		window_send_us += send_elapsed_us;
		if(send_elapsed_us > window_max_send_us)
		    window_max_send_us = send_elapsed_us;
		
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

		if(report_count % summary_reports == 0)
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
		    CHIAKI_LOGI(control->takion->log,
                "BUILD_B4_FEEDBACK_TIMING: reports=%llu monotonic_us=%llu interval_ms=%u min_ms=%.3f mean_ms=%.3f max_ms=%.3f send_mean_us=%.2f send_max_us=%llu empty=%llu wire_received=%llu wire_lost=%llu effective_minus_wire=%.2f",
                (unsigned long long)report_count, (unsigned long long)chiaki_time_now_monotonic_us(), interval_ms,
                window_min_interval_us / 1000.0, window_interval_sum_us / (1000.0 * summary_reports), max_interval_us / 1000.0,
                (double)window_send_us / summary_reports, (unsigned long long)window_max_send_us,
                (unsigned long long)window_empty, (unsigned long long)window_wire_received,
                (unsigned long long)window_wire_lost, window_effective_lost - (double)window_wire_lost);
            CHIAKI_LOGI(control->takion->log,
                "BUILD_B5_LOSS_SUMMARY: reports=%u monotonic_us=%llu original_wire_lost=%llu transmitted_lost=%llu suppressed_reports=%llu zero_reports=%llu",
                summary_reports, (unsigned long long)chiaki_time_now_monotonic_us(),
                (unsigned long long)window_original_wire_lost,
                (unsigned long long)window_wire_lost,
                (unsigned long long)window_suppressed_reports,
                (unsigned long long)window_zero_reports);
            window_original_wire_lost = 0;
            window_suppressed_reports = 0;
            window_zero_reports = 0;
            window_send_us = 0;
            window_max_send_us = 0;
            window_min_interval_us = UINT64_MAX;
            window_interval_sum_us = 0;
            window_empty = 0;
            window_wire_received = 0;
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
