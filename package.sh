#!/bin/sh
# package.sh -- build both artifacts, verify them, and make the SD-card zip.
#
#   ./package.sh          -> dist/nova2_nx_sd_v<version>.zip
#
# The version comes from launcher/Makefile's APP_VERSION.
set -e
HERE=$(cd "$(dirname "$0")" && pwd)
cd "$HERE"

VERSION=$(sed -n 's/^APP_VERSION *:= *//p' launcher/Makefile)
[ -n "$VERSION" ] || { echo "package.sh: no APP_VERSION in launcher/Makefile"; exit 1; }

./build.sh
# the launcher's romfs carries the freshly built program; make has no way to
# see that from the .mk, so drop the old NRO and let it relink
mkdir -p launcher/romfs
cp nova2_nx.nsp launcher/romfs/nova2_nx.nsp
cp nova2_nx.build launcher/romfs/nova2_nx.build
rm -f launcher/nova2_nx.nro launcher/nova2_nx.nacp launcher/nova2_nx.elf
./launcher/build.sh

python3 tools/package.py "dist/nova2_nx_sd_v$VERSION.zip"
