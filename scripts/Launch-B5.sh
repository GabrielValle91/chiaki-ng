#!/usr/bin/env bash
# Place beside the extracted GitHub artifact. Run as the desktop user.
set -eu
cd -- "$(dirname -- "${BASH_SOURCE[0]}")"
app=Chiaki-B5-x86_64.AppImage
if [[ ! -f "$app" || ! -f SHA256SUMS ]]; then
    echo "Extract $app and SHA256SUMS beside this launcher first." >&2
    exit 1
fi
sha256sum --check --strict SHA256SUMS
chmod u+x "$app"
export CHIAKI_B4_INTERVAL_MS=100 CHIAKI_B5_LOSS_MODE=zero CHIAKI_B3_RECOVERED_WEIGHT=25
echo 'B5 experimental feedback enabled. Set 1080p, 60 FPS, HEVC and 25000 kbps in Chiaki.'
exec "./$app" --appimage-extract-and-run "$@"
