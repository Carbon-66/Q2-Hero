#!/bin/sh
# host build of the whole game (x86-64 Linux), for the tests: alsa_fake.c stands in for alsa-lib
set -e
cd "$(dirname "$0")/.."
OUT=${OUT:-build/host} # OUT=build/host-flags HOSTDEFS=-DHERO_FLAGS: with Flag This Spot
mkdir -p "$OUT"
clang -O2 -g $HOSTDEFS -fno-math-errno -Wall -Wextra -Wno-unused-parameter -Werror -pthread src/*.c test/alsa_fake.c -o "$OUT/q2-hero"
clang -shared -fPIC -O1 -w test/fbshim.c -o "$OUT/fbshim.so" -ldl
