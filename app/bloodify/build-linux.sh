#!/bin/bash
# Builds out/bloodify-linux/: release binary, fonts, license notices, and optional icon/desktop files.
set -euo pipefail
cd "$(dirname "$0")/../.."
# shellcheck disable=SC1091
source env-linux.sh

new="out/.bloodify-linux"
out="out/bloodify-linux"
old="out/.bloodify-linux.old"
cleanup() {
  rm -rf "$new" "$old"
}
trap cleanup EXIT

rm -rf "$new" "$old"
mkdir -p "$new/fonts"

echo "Building bloodify.programs.main (release)..."
blood build --release --opt z --lto full bloodify.programs.main -o "$new/bloodify"

echo "Copying fonts..."
# SerifGeist uses the serif title. Only the screenshot program needs geist-title.
cp app/bloodify/fonts/{geist-{regular,medium,half,bold},serif-title}.ttf app/bloodify/fonts/*.txt "$new/fonts/"

echo "Building NOTICES.txt..."
{
  cat NOTICE
  for f in LICENSE librespot/NOTICE vorbis/NOTICE app/bloodify/NOTICE licenses/*; do
    printf '\n\n======== %s ========\n\n' "$f"
    cat "$f"
  done
} > "$new/NOTICES.txt"

# Few systems have wgpu-native: the program looks for it beside itself first.
cp -L "$(ldd "$new/bloodify" | awk '/libwgpu_native/ {print $3}')" "$new/"
# A sixth of it are names that only a debugger reads.
strip --strip-unneeded "$new/libwgpu_native.so"
patchelf --set-rpath '$ORIGIN:/usr/local/lib' "$new/bloodify"

cp app/bloodify/linux/bloodify.png app/bloodify/linux/bloodify.desktop "$new/"

if [ -d "$out" ]; then
  mv "$out" "$old"
fi
mv "$new" "$out"
rm -rf "$old"

echo "$out  $(du -sh "$out" | cut -f1)"
