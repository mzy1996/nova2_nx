#!/bin/sh
# run_tests.sh -- the host-side tests (no console, no ARM toolchain).
#
# Only the parts of the port whose logic is pure can be tested here:
#   * the JNI signature parsing that guards every Java argument read
#     (source/mc2_jni_args.h);
#   * one sound voice's arithmetic -- resampling, looping, end of sample
#     (source/mc2_mix.h).
# Both headers are what the shipped program compiles, not copies.
#
# The MSYS2 gcc produces Cygwin binaries, which this environment cannot start
# (its shared-memory setup is blocked), so clang64 is used: it emits native
# Windows executables.
set -e
HERE=$(cd "$(dirname "$0")" && pwd)
cd "$HERE"

CC=${CC:-/clang64/bin/clang}
[ -x "$CC" ] || { echo "run_tests.sh: no compiler at $CC"; exit 1; }

for t in jni_args mix keys; do
  $CC -std=c99 -Wall -Wextra -I../source "test_$t.c" -o "test_$t.exe"
  echo "== $t =="
  "./test_$t.exe"
done
