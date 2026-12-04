#!/bin/sh
# build.sh -- build nova2_nx.nsp with devkitARM + libnx32, no Docker.
#
# The upstream ports build inside the vita2hos toolchain image; this machine
# has the same pieces natively, in MSYS2/devkitPro:
#   * devkitARM / devkitA64 / switch-tools from devkitPro;
#   * libnx32 installed at $(DEVKITPRO)/libnx32 (with miniz);
#   * Mesa 32-bit built into ./portlibs32.
# Run from MSYS2:  ./build.sh [make args]   (e.g. ./build.sh clean)
set -e
HERE=$(cd "$(dirname "$0")" && pwd)
: "${DEVKITPRO:=/opt/devkitpro}"
export DEVKITPRO
export DEVKITARM="$DEVKITPRO/devkitARM"
export PATH="$DEVKITARM/bin:$DEVKITPRO/tools/bin:$PATH"

TARGET=nova2_nx
PROGRAM_ID=0x01000000000010D4

make -C "$HERE" -j"$(nproc)" "$@"

case " $* " in
*" clean "* | *" rt-files "*) exit 0 ;;
esac

[ -f "$HERE/$TARGET.nsp" ] || exit 0
PY=python3
command -v "$PY" >/dev/null 2>&1 || PY=python
"$PY" "$HERE/tools/check_nso.py" "$HERE/build/$TARGET.nso" "$HERE/$TARGET.elf"
"$PY" "$HERE/tools/check_npdm.py" "$HERE/$TARGET.nsp" "$PROGRAM_ID"
