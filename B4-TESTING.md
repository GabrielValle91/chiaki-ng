# B4 congestion feedback experiment

Base: B3. Default cadence remains 200 ms. B3 FEC weighting, loss cap and integer conversion remain unchanged. No new RTT interpretation or PS5 bitrate override is implemented.

## Windows test

Close all Chiaki instances before launching from PowerShell in the executable folder:

```powershell
$env:CHIAKI_B4_INTERVAL_MS = '100'
.\chiaki.exe --opengl
```

Supported values: 50, 100, 200 (milliseconds). Missing or invalid values fall back to 200. Run separate sessions for each value; confirm BUILD_B4_CONFIG in the session log. Reset with `Remove-Item Env:CHIAKI_B4_INTERVAL_MS`.

Use wired desktop and PS5 on the same Deco, 1080p60 HEVC SDR, 15000 kbps, same game and scene/activity, decoder and renderer. Run 200, 100 and 50 ms sessions for comparable durations (ideally 150–180 minutes each). Keep background traffic controlled and record activity changes. Stop if the alternate cadence causes instability. The earlier E1 run used 15000 kbps, not 25000.

## Logs

- BUILD_B4_CONFIG: actual interval and summary size.
- BUILD_B4_FEEDBACK_TIMING: monotonic timestamp, report count, interval distribution, local send-call duration, empty reports, wire counts and effective-minus-wire discrepancy. Summaries cover approximately five seconds; a final partial window is not emitted.
- BUILD_B4_QUALITY: monotonic receive timestamp, time since previous quality report, target bitrate, raw remote RTT, upstream loss and bitrate, remote loss.
- Existing B/B3 log labels retained for compatibility.

Local send-call completion does not establish PS5 receipt or acknowledgement. Remote RTT units/semantics are unverified. Changing report cadence also changes packet aggregation windows and integer rounding frequency, so compare raw and effective/wire loss totals alongside bitrate. The existing protocol advertisement is unchanged; PS5 support for alternate cadence is experimental. Do not infer causation from correlation alone.

Compare target decay, remote RTT distribution, raw/wire loss, feedback timing and NIC discards. This is a diagnostic build, not a confirmed bitrate fix.
