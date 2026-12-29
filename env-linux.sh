# Source this on Linux: puts the Blood toolchain on PATH without macOS Xcode/SDK variables.
export PATH="$HOME/.blood/bin:$PATH"
# Route Blood's clang through the wrapper that re-enables GNU inline asm
# (needed by pkg/ui on Clang 23 / Arch). Keep a user-set BLOOD_CC as the
# real compiler the wrapper calls; never capture the wrapper itself
# (this file is sourced again by build-linux.sh).
case "${BLOOD_CC:-}" in
  */scripts/clang-linux.sh) ;;
  *)
    if [ -n "${BLOOD_CC:-}" ] && [ -z "${BLOOD_REAL_CC:-}" ]; then
      export BLOOD_REAL_CC="$BLOOD_CC"
    fi
    ;;
esac
_bloodify_root="$(cd "$(dirname "${BASH_SOURCE[0]:-$0}")" && pwd)"
export BLOOD_CC="$_bloodify_root/scripts/clang-linux.sh"
unset _bloodify_root
