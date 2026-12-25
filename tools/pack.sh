#!/usr/bin/env bash
# Packs the finished app from build-tile.sh into dist/PPSA93947.zip, with the licences.
set -euo pipefail
cd "$(dirname "$(realpath "$0")")/.."
OUT=build/pack; rm -rf $OUT dist/PPSA93947.zip; mkdir -p $OUT/licenses
cp -r dist/PPSA93947 LICENSE THIRD_PARTY_NOTICES.md $OUT/
cp ../dav1d/dav1d-1.5.5/COPYING $OUT/licenses/dav1d.txt
cp ../ps5-toolkit/unpacked/opt/ps5-payload-sdk/target/user/homebrew/share/licenses/SDL2/LICENSE.txt $OUT/licenses/SDL2.txt
# The rest of the texts, as the Linux packages of the same projects carry them.
for p in ffmpeg:libavutil58 x264:libx264-164 curl:libcurl4t64 openssl:libssl3t64 libpsl:libpsl5t64 freetype:libfreetype6 libwebp:libwebp7 libpng:libpng16-16t64 zlib:zlib1g bzip2:libbz2-1.0 xz:liblzma5 zstd:libzstd1 noto-fonts:fonts-noto-core noto-emoji:fonts-noto-color-emoji dejavu:fonts-dejavu-core; do
    cp -L "/usr/share/doc/${p#*:}/copyright" "$OUT/licenses/${p%%:*}.txt"
done
for l in LGPL-2.1 Apache-2.0; do cp -L /usr/share/common-licenses/$l $OUT/licenses/$l.txt; done
(cd $OUT && find . -type f | LC_ALL=C sort | sed 's|^\./||' | TZ=UTC zip -X -q -9 ../../dist/PPSA93947.zip -@)
(cd dist && sha256sum PPSA93947.zip > SHA256SUMS)
echo "Packed dist/PPSA93947.zip"
