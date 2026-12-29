#!/bin/sh
set -e
cd "$(dirname "$0")"
out="${TMPDIR:-/tmp}/sound-linux-check"
mkdir -p "$out"
pw_cflags="$(pkg-config --cflags libpipewire-0.3)"
pw_libs="$(pkg-config --libs libpipewire-0.3)"
flags="-std=c17 -g -Wall -Wextra $pw_cflags"
libs="$pw_libs -lm -pthread"

clang $flags -O2 -c files.c -o "$out/files.o"
clang $flags -O2 -c speaker.c -o "$out/speaker.o"
clang $flags -O2 -c tap.c -o "$out/tap.o"
clang $flags -O2 check.c files.c speaker.c tap.c $libs -o "$out/plain" && "$out/plain"
clang $flags -O1 -fsanitize=address,undefined check.c files.c speaker.c tap.c $libs -o "$out/asan" && "$out/asan"
clang $flags -O1 -fsanitize=thread check.c files.c speaker.c tap.c $libs -o "$out/tsan" && "$out/tsan"
