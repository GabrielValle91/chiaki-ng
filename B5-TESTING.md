# B5 controlled loss-feedback experiment

Base B4 (233d344). Normal is the default and preserves B4 outgoing counts, loss calculation and cadence. B5 changes only the outgoing lost field in zero mode; B4's computed received field is unchanged (it may already reflect B4 weighting/clamping, not necessarily raw receipt). Actual measured loss, FEC, IDR requests, frame corruption and target quality reports are retained. No change to initial LaunchSpec loss estimate or other protocol messages. Local send success does not prove receipt by PS5.

## Windows — fresh session, zero from start

Close all Chiaki instances. From the B5 executable folder in PowerShell:

```powershell
$env:CHIAKI_B4_INTERVAL_MS = "100"
$env:CHIAKI_B5_LOSS_MODE = "zero"
.\chiaki.exe
```

## Windows — switch within session

Use an absolute local ASCII path under your own control, not a network share. In the launch shell:

```powershell
$env:CHIAKI_B4_INTERVAL_MS = "100"
$env:CHIAKI_B5_LOSS_MODE = "file"
$env:CHIAKI_B5_LOSS_FILE = Join-Path $env:USERPROFILE "chiaki-b5-zero.flag"
Remove-Item -LiteralPath $env:CHIAKI_B5_LOSS_FILE -ErrorAction SilentlyContinue
.\chiaki.exe
```

In a second PowerShell, after normal-mode decay has begun:

```powershell
$flag = Join-Path $env:USERPROFILE "chiaki-b5-zero.flag"
New-Item -ItemType File -Path $flag -Force | Out-Null
```

Remove the flag to restore normal feedback:

```powershell
Remove-Item -LiteralPath $flag -ErrorAction SilentlyContinue
```

The feedback thread polls the sentinel roughly once per second; it need only be readable, contents ignored. Missing/unreadable file means normal. Initial file-mode config reports initial_zero=0 before the first poll; verify MODE_CHANGE and zero_reports. Delete flag after testing. Avoid network paths or slow filesystem operations. Normal and zero modes do not poll the filesystem.

## Control

Close Chiaki and set CHIAKI_B5_LOSS_MODE to normal, or remove that environment variable. Preserve 100 ms feedback cadence for comparisons.

## Test plan

Use laptop RTX 4080 preference for the new executable path, 25 Mbps, 1080p60 HEVC SDR, same decoder/renderer, 5 GHz 802.11ac, V3.4 roaming restrictions, same location and game/activity. First run zero from session start for 30–60 min; then run file mode from a clean session, initially normal, and switch after sustained degradation. Record switch time and allow time for recovery. Stop if severe artifacts or freezes recur. Compare against matched B5 normal runs and W1c. Zero mode is diagnostic only on local LAN and may worsen actual congestion. Do not infer effectiveness from a loss-free session alone. A 25 Mbps wired control is also useful.

## Logs

- BUILD_B5_CONFIG: selected mode and cadence.
- BUILD_B5_MODE_CHANGE: effective mode transition and monotonic timestamp.
- BUILD_B5_LOSS_OVERRIDE: original B4 wire count and actual outgoing count at each suppressed nonzero report.
- BUILD_B5_LOSS_SUMMARY: per complete ~5-second window, original B4 wire loss, outgoing loss, suppressed report count, zero-mode report count.
- B3 raw/effective loss and B4 timing/quality logs retained. Existing wire fields now reflect outgoing counts after override; effective_minus_wire includes deliberate suppression in zero mode. Final partial summary window not emitted; per-report override and send logs still available. No claim of a fixed PS5 bitrate or known internal adaptation algorithm.

Windows build/runtime not validated at source commit time.
