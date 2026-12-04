#!/bin/sh
# make_forwarder.sh -- package the launcher NRO as an installable title NSP.
#
#   tools/make_forwarder.sh                 -> dist/mc2bp_nx_forwarder.nsp
#   KEYS=/path/to/prod.keys tools/make_forwarder.sh
#
# Why this needs keys: an installable NSP is a set of NCAs, and an NCA is
# encrypted with the console's header key and application key area. hacBrewPack
# does the packaging but cannot invent those keys -- they come from the user's
# own console (prod.keys, dumped with Lockpick_RCM). Nothing here generates or
# ships keys.
#
# What ends up in the NSP: the 64-bit launcher as the program, with its romfs
# carrying mc2bp_nx.nsp (the 32-bit game program). On first launch the
# launcher writes that payload to /atmosphere/contents/<its own title id>/
# exefs.nsp and restarts itself, so one installed title is all the player needs.
#
# Requirements: ./build.sh && ./launcher/build.sh first (the launcher's romfs is
# built from mc2bp_nx.nsp), plus hacBrewPack on PATH or in tools/bin.
set -eu
HERE="$(cd "$(dirname "$0")/.." && pwd)"
cd "$HERE"

OUT="dist/mc2bp_nx_forwarder.nsp"
WORK="build/forwarder"
TITLEID="01000000000010D2"
TITLENAME="Modern Combat 2 Black Pegasus"
PUBLISHER="Gameloft"

[ -f launcher/mc2bp_nx.nro ] || { echo "no launcher/mc2bp_nx.nro -- run ./build.sh && ./launcher/build.sh" >&2; exit 1; }
[ -f mc2bp_nx.nsp ]    || { echo "no mc2bp_nx.nsp -- run ./build.sh" >&2; exit 1; }

# hacBrewPack, wherever it is
HB=""
for c in hacbrewpack hacBrewPack tools/bin/hacbrewpack tools/bin/hacBrewPack; do
  if command -v "$c" >/dev/null 2>&1; then HB="$(command -v "$c")"; break; fi
  if [ -x "$c" ]; then HB="$c"; break; fi
done
[ -n "$HB" ] || {
  cat >&2 <<'MSG'
make_forwarder.sh: hacBrewPack not found.

Get it from https://github.com/The-4n/hacBrewPack/releases and put the binary in
tools/bin/ (or on PATH), then run this again. It is the tool that turns an NRO
into NCAs/NSP.
MSG
  exit 1
}

KEYS="${KEYS:-}"
if [ -z "$KEYS" ]; then
  for k in prod.keys keys.dat keys.txt keys.ini "$HOME/.switch/prod.keys"; do
    [ -f "$k" ] && { KEYS="$k"; break; }
  done
fi
[ -n "$KEYS" ] && [ -f "$KEYS" ] || {
  cat >&2 <<'MSG'
make_forwarder.sh: no keyset found.

An installable NSP is encrypted NCAs, so a keyset is required. Dump it from your
own console with Lockpick_RCM (prod.keys) and either drop it next to this script
or point at it:

    KEYS=/path/to/prod.keys tools/make_forwarder.sh

No keys are generated or shipped here.
MSG
  exit 1
}

echo "==> program: launcher NRO -> NSO + NPDM"
mkdir -p "$WORK/exefs"
elf2nso launcher/mc2bp_nx.elf "$WORK/exefs/main"
npdmtool tools/forwarder/npdm.json "$WORK/exefs/main.npdm"

echo "==> packaging NCAs with $HB"
rm -rf "$WORK/out"
mkdir -p "$WORK/out"
"$HB" --exefsdir "$WORK/exefs" \
      --romfsdir launcher/romfs \
      --control launcher/mc2bp_nx.nacp \
      --icon launcher/icon.jpg \
      --keyset "$KEYS" \
      --titleid "$TITLEID" \
      --titlename "$TITLENAME" \
      --titlepublisher "$PUBLISHER" \
      --nspdir "$WORK/out"

NSP="$(ls "$WORK/out"/*.nsp 2>/dev/null | head -1)"
[ -n "$NSP" ] || { echo "hacBrewPack produced no .nsp in $WORK/out" >&2; exit 1; }

mkdir -p dist
cp "$NSP" "$OUT"
echo "==> $OUT ($(wc -c < "$OUT") bytes)"
echo "    Install it with any title installer (sigpatches required for the"
echo "    NCAs to pass signature checks)."
