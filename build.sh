#!/usr/bin/env bash
# Build static helper binaries (needs zig: pip install ziglang) and pack the zip.
set -euo pipefail
cd "$(dirname "$0")"
VERSION=${VERSION:-$(git describe --tags --always 2>/dev/null || echo dev)}
ZIG=${ZIG:-"python3 -m ziglang"}
mkdir -p bin dist
for t in arm-linux-musleabi:arm aarch64-linux-musl:arm64 x86-linux-musl:x86 x86_64-linux-musl:x86_64; do
  $ZIG cc -target "${t%%:*}" -Os -static -s -Wall -o "bin/nsw-${t##*:}" src/nsw.c
done
OUT="dist/NoSetupWizard-Universal-$VERSION.zip"
rm -f "$OUT"
zip -X -r9 "$OUT" META-INF bin files -x "*.DS_Store" >/dev/null
echo "built $OUT"; unzip -l "$OUT"
