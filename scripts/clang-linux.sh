#!/bin/sh
# Clang wrapper for Blood on Linux.
#
# pkg/ui's linux/shell_linux.c uses GNU-style inline assembly
# (__asm__ ".section .deplibs,...") to declare its shared-library deps.
# Recent Clang (23, as shipped by Arch) disables GNU inline asm by
# default, so the build dies with "GNU-style inline assembly is disabled".
# Blood does not forward CFLAGS to clang, and BLOOD_CC must be a single
# executable path, so this wrapper injects -fgnu-inline-asm instead.
# Set BLOOD_REAL_CC to use a specific clang binary.
#
# Blood itself passes -fno-gnu-inline-asm, and clang honors the last
# such flag, so prepending ours (the first version of this wrapper)
# lost. Drop Blood's -fno-gnu-inline-asm and append -fgnu-inline-asm
# after everything else (including any @response-file, whose flags
# expand in place), but before a "--" separator if one is present.
count=$#
inserted=0
i=0
while [ "$i" -lt "$count" ]; do
  arg=$1
  shift
  i=$((i + 1))
  case "$arg" in
    -fno-gnu-inline-asm) ;;
    --)
      if [ "$inserted" -eq 0 ]; then
        set -- "$@" -fgnu-inline-asm
        inserted=1
      fi
      set -- "$@" "$arg"
      ;;
    *) set -- "$@" "$arg" ;;
  esac
done
if [ "$inserted" -eq 0 ]; then
  set -- "$@" -fgnu-inline-asm
fi
exec "${BLOOD_REAL_CC:-clang}" "$@"
