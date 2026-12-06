#!/usr/bin/env bash
# The Linux desktop app, kp_desktop: the web version's page (web/app, built with npm) in a Chrome/Chromium/Edge app
# window, with the radio native (libusb, as kp_live) instead of WebAssembly + WebUSB. Also kp_desktop_sim (the
# same against a recording: KP_SIM_FILE=rec.cs16 build/desktop/kp_desktop_sim).
# Inside nix-shell, or on a distro with cmake, ninja, a C++20 compiler, libusb 1.0 headers, Node/npm and mipsel
# binutils (Fedora: binutils-mips64-linux-gnu plus mipsel-linux-gnu-{as,ld,objcopy} wrappers, or point
# KEPYUR_MIPS_PREFIX at them).
#   scripts/build-desktop-gui.sh            build
#   scripts/build-desktop-gui.sh --install  build, then add Kepyur to the desktop's app menu (~/.local/share/applications)
set -euo pipefail
ROOT=$(cd "$(dirname "$0")/.." && pwd)
npm ci --prefix "$ROOT/web/app" --no-audit --no-fund
npm run build --prefix "$ROOT/web/app"
cmake -S "$ROOT/native" -B "$ROOT/build/desktop" -G Ninja -DKEPYUR_RADIO=ON >/dev/null
ninja -C "$ROOT/build/desktop" kp_desktop kp_desktop_sim wsdr_usbmode
if [[ "${1:-}" == --install ]]; then
  APPS=${XDG_DATA_HOME:-$HOME/.local/share}/applications
  mkdir -p "$APPS"
  cat >"$APPS/kepyur.desktop" <<DESKTOP
[Desktop Entry]
Type=Application
Name=Kepyur
Comment=Analog and HDZero FPV receiver (RTL8812BU adapter)
Exec=$ROOT/build/desktop/kp_desktop
Icon=$ROOT/web/app/public/icon-512.png
Terminal=false
Categories=AudioVideo;Video;
StartupWMClass=kepyur
DESKTOP
  echo "added $APPS/kepyur.desktop"
fi
echo "run: $ROOT/build/desktop/kp_desktop"
