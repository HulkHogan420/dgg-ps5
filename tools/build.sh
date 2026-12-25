#!/usr/bin/env bash
# Builds the PS5 app into dist/DGG, or with "laptop" a copy for testing here.
set -euo pipefail
cd "$(dirname "$(realpath "$0")")/.."
SDK="$(realpath "${PS5_PAYLOAD_SDK:-../ps5-toolkit/unpacked/opt/ps5-payload-sdk}")"
HB="$SDK/target/user/homebrew"
FLAGS=(${LIMIT:+-DDGG_LIMIT=$LIMIT} -std=c++17 -O2 -Wall -Wextra -Wno-missing-field-initializers)
OUT="build/${1:-ps5}"
mkdir -p "$OUT"
bash tools/build-dav1d.sh "${1:-ps5}"
AVIF="build/dav1d/${1:-ps5}/libdav1d.a"
FLAGS+=(-I../dav1d/dav1d-1.5.5/include)
if [ "${1:-ps5}" = laptop ]; then
    # This laptop has the libraries but not all their headers, so borrow the toolkit's.
    mkdir -p "$OUT/include"
    ln -sfn "$HB/include/SDL2" "$OUT/include/SDL2"
    ln -sfn "$HB/include/curl" "$OUT/include/curl"
    CXX=(g++ "${FLAGS[@]}" -g ${EXTRA:-} -I"$OUT/include" $(pkg-config --cflags freetype2 libavformat libavcodec libswscale libswresample libavutil))
    LINK=(-l:libSDL2-2.0.so.0 -l:libcurl.so.4 $(pkg-config --libs freetype2 libavformat libavcodec libswscale libswresample libavutil libwebpdemux libwebp) -pthread)
else
    export PS5_PAYLOAD_SDK="$SDK"
    CXX=("$SDK/bin/prospero-clang++" "${FLAGS[@]}" -I"$HB/include" -I"$HB/include/freetype2")
    LINK=(-lSDL2main $("$SDK/bin/prospero-pkg-config" --libs --static sdl2 freetype2 libcurl libwebpdemux libwebp libavformat libavcodec libswscale libswresample libavutil))
fi
jobs=()
for f in src/*.cpp; do "${CXX[@]}" -c "$f" -o "$OUT/$(basename "$f" .cpp).o" & jobs+=($!); done
for j in "${jobs[@]}"; do wait "$j"; done
"${CXX[@]}" "$OUT"/*.o -o "$OUT/dgg" "$AVIF" "${LINK[@]}"
if [ "${1:-ps5}" = laptop ]; then echo "Built $OUT/dgg"; exit; fi
"$SDK/bin/prospero-strip" "$OUT/dgg"
mkdir -p dist/DGG
cp "$OUT/dgg" dist/DGG/eboot.elf
cp -r assets package/. dist/DGG/
echo "Built dist/DGG"
du -sh dist/DGG | cut -f1
