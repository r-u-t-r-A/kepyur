#!/usr/bin/env bash
# The desktop app for Windows, cross-compiled on Linux with MinGW-w64 (native/cmake/mingw-w64.cmake): the radio native
# (libusb on the WinUSB driver), the web version's page in an Edge/Chrome app window. Out: build/windows/kepyur-desktop/
# (Kepyur.exe, Kepyur-driver.exe: the adapter's driver setup, their DLLs, site\, README.txt) and
# build/windows/kepyur-desktop-windows.zip.
# Needs: the toolchain file's packages, Node/npm, and the mipsel binutils the radio needs on Linux too
# (KEPYUR_MIPS_PREFIX). Also builds kp_desktop_sim.exe (the app against a recording, KP_SIM_FILE) in build/windows.
set -euo pipefail
ROOT=$(cd "$(dirname "$0")/.." && pwd)
TRIPLE=${MINGW_TRIPLE:-x86_64-w64-mingw32}
SYSROOT=${MINGW_SYSROOT:-/usr/$TRIPLE/sys-root/mingw}
B=$ROOT/build/windows
command -v "$TRIPLE-g++" >/dev/null || { echo "no $TRIPLE-g++: sudo dnf install mingw64-gcc-c++ mingw64-winpthreads-static" >&2; exit 1; }
# libusb is built from the submodule, with WinUSB's RAW_IO (native/cmake/libusb_windows.cmake)
[[ -f $ROOT/third_party/libusb/libusb/core.c ]] || { echo "no third_party/libusb: git submodule update --init third_party/libusb" >&2; exit 1; }

npm ci --prefix "$ROOT/web/app" --no-audit --no-fund
npm run build --prefix "$ROOT/web/app"
cmake -S "$ROOT/native" -B "$B" -G Ninja -DCMAKE_TOOLCHAIN_FILE="$ROOT/native/cmake/mingw-w64.cmake" \
  -DMINGW_TRIPLE="$TRIPLE" -DMINGW_SYSROOT="$SYSROOT" -DCMAKE_BUILD_TYPE=Release -DKEPYUR_RADIO=ON >/dev/null
ninja -C "$B" kp_desktop kp_desktop_sim kp_driver

OUT=$B/kepyur-desktop
rm -rf "$OUT" "$B/kepyur-desktop-windows.zip"
mkdir -p "$OUT"
cp "$B/kp_desktop.exe" "$OUT/Kepyur.exe"
cp "$B/Kepyur-driver.exe" "$OUT/Kepyur-driver.exe"
"$TRIPLE-strip" "$OUT/Kepyur.exe" "$OUT/Kepyur-driver.exe"
cp -r "$ROOT/build/web/site" "$OUT/site"
# the DLLs it needs that Windows does not have, from the sysroot (and theirs in turn)
need() { "$TRIPLE-objdump" -p "$1" | sed -n 's/^\s*DLL Name: //p'; }
todo=("$OUT/Kepyur.exe" "$OUT/Kepyur-driver.exe")
while ((${#todo[@]})); do
  f=${todo[0]}; todo=("${todo[@]:1}")
  for d in $(need "$f"); do
    src=$SYSROOT/bin/$d
    if [[ -f $src && ! -f $OUT/$d ]]; then cp "$src" "$OUT/"; todo+=("$OUT/$d"); fi
  done
done
cat >"$OUT/README.txt" <<'TXT'
Kepyur desktop for Windows: analog and HDZero FPV video from a TP-Link Archer T4U v3 / T3U / T3U Plus
or Cudy WU1400 (RTL8812BU) adapter, with the receiver running natively (no WebUSB).

Run: Kepyur.exe. It opens in a window of Edge or Chrome (its own profile; your browser is untouched) and
ends when you close that window. Keep the folder together (site\, Kepyur-driver.exe and the DLLs beside the .exe).
Windows may warn that the program is unrecognised (it is not signed): More info > Run anyway.

First time: plug the adapter into a USB 3 port. Kepyur says "Set up the adapter's driver": click Set up driver
and allow Windows' permission prompt. Kepyur-driver.exe installs Microsoft's own WinUSB driver (no Zadig) through
a small driver package for the adapter's USB ID only, which Windows ranks above its Wi-Fi driver: Windows keeps it
after a replug, a restart or Windows Update, and puts it on by itself on another USB port. Every other device is
left alone. Like Zadig, the package is signed with a certificate made on this PC (private key deleted right after).
- Undo (Troubleshooting > Undo: use as Wi-Fi again) removes the package and the certificate and gives the adapter
  its Wi-Fi driver back. It also removes the driver install block earlier Kepyur versions set (which blocked Zadig).
- Log: %LOCALAPPDATA%\Kepyur\driver.log. By hand, from an administrator terminal:
  Kepyur-driver.exe status | install | undo | package
Start Kepyur from a terminal (or with --console) to see its log; Kepyur.exe --help lists the options.
The stream's USB reads use WinUSB's RAW_IO mode (more throughput); to compare without it, start Kepyur from
PowerShell with  $env:KEPYUR_RAW_IO='0'; .\Kepyur.exe --console
TXT
(cd "$B" && zip -qr kepyur-desktop-windows.zip kepyur-desktop)
ls -la "$OUT"
echo "built $B/kepyur-desktop-windows.zip"
