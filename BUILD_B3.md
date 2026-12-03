# Experimental B3 (based on B1/B2)

B3 records actual received video source/parity units separately from source units reconstructed by a successful FEC flush. It finalizes statistics once at the next frame boundary, after final recovery and any late arrivals. Audio sequence and missing parity loss retain full weight. Failed FEC frames receive no recovery credit. Entirely absent frames have unknown unit counts; existing corrupt-frame/IDR handling is unchanged.

Congestion feedback defaults to 25% weight for recovered source loss, 100% for remaining raw loss; the existing configurable loss cap and 16-bit normalization remain. Fractional effective units are truncated in the wire report, not in raw logs. The PS5 still controls its encoder target; this experimental policy is not a fixed-bitrate override or proven recovery mechanism. Do not use reduced weighting to ignore an overloaded link.

Set CHIAKI_B3_RECOVERED_WEIGHT to an integer 0–100 before launching Chiaki; 100 is a raw-loss control using the corrected B3 accounting (not byte-for-byte B2). Unset for the default 25. The startup BUILD_B3_CONFIG line confirms the setting. Compare the same workload and network, including a wired control. Keep the 5% existing cap and 25 Mbps configuration for the first comparison.

New logs: BUILD_B3_FRAME_STATS, BUILD_B3_FEC_FEEDBACK, BUILD_B3_FEC_SUMMARY, BUILD_B_VIDEO_RATE, BUILD_B_TARGET_CHANGE. Existing B2 log formats and reorder configuration are retained. Actual video rate is successfully assembled video bytes per elapsed reporting interval, not displayed FPS or total link traffic. Tests are registered in chiaki-unit under /chiaki/packetstats. Build and run tests before gaming; no automatic reconnect or corrupt-frame suppression is implemented.
