#!/bin/sh
# launcher/build.sh -- the 64-bit NRO that installs the 32-bit program as an
# Atmosphère ExeFS override for its forwarder. Upstream this runs in
# devkitpro/devkita64; here the same toolchain is in devkitPro's MSYS2, so it
# is a plain make (the runtime's launcher/build.sh does the docker mount).
set -e
HERE="$(cd "$(dirname "$0")" && pwd)"
: "${DEVKITPRO:=/opt/devkitpro}"
export DEVKITPRO
export DEVKITA64="$DEVKITPRO/devkitA64"
export PATH="$DEVKITA64/bin:$DEVKITPRO/tools/bin:$PATH"
PAYLOAD=nova2_nx
PORT="$(cd "$HERE/.." && pwd)"
if [ "$1" != "clean" ]; then
  [ -f "$PORT/$PAYLOAD.nsp" ] && [ -f "$PORT/$PAYLOAD.build" ] || {
    echo "build the wrapper first (../build.sh)"
    exit 1
  }
fi
exec make -C "$HERE" -j"$(nproc)" A32="$PORT/runtime" "$@"
