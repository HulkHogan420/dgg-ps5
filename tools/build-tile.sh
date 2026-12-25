#!/usr/bin/env bash
# Builds DGG as a home screen tile for ShadowMount, into dist/PPSA93947.
# Uses the packing tools from ps5-native-app-boilerplate (GPL-3.0, by BlackBearReloaded).
set -euo pipefail
cd "$(dirname "$(realpath "$0")")/.."
ROOT="$(realpath ..)"
NATIVE="$ROOT/ps5-template/tooling/native"
export PS5_PAYLOAD_SDK="$ROOT/ps5-toolkit/unpacked/opt/ps5-payload-sdk"
SDK="$PS5_PAYLOAD_SDK"; HB="$SDK/target/user/homebrew"; L="$SDK/target/lib"
OUT=build/tile; APP=dist/PPSA93947
mkdir -p $OUT/o
bash tools/build-dav1d.sh ps5
CC=(sh "$ROOT/ps5-template/tooling/prospero-clang18" -O2 -fPIC -ffunction-sections -fdata-sections -D__PROSPERO__ -DTILE -DDGG_LIMIT=${LIMIT:-0} ${DIAG:+-DDIAG ${KEYS:+-DDGG_SCRIPT="\"${KEYS// /,}\""} -DDGG_CHANNEL="\"${CHANNEL:-destiny}\""} -Wall -Wextra -Wno-missing-field-initializers -I"$HB/include" -I"$HB/include/freetype2" -I../dav1d/dav1d-1.5.5/include)
if [ ! -x $OUT/native-tool ]; then clang++-18 -std=c++20 -O2 "$NATIVE"/{native_app_builder,self_container,elf_object,sce_module_writer}.cpp -lz -o $OUT/native-tool; fi
if [ ! -f $OUT/libc.prx ]; then
    clang++-18 -std=c++20 -O2 "$NATIVE/libc_builder.cpp" -o $OUT/libc-builder
    $OUT/libc-builder "$NATIVE/runtime/api-surface.txt" "$NATIVE/runtime/imports.txt" $OUT/libc.raw.elf
    $OUT/native-tool self --sign --in $OUT/libc.raw.elf --out $OUT/libc.prx
fi
(cd $OUT && sha256sum --check --strict --quiet "$ROOT/ps5-template/runtime/libc.prx.sha256")
jobs=()
for f in src/*.cpp; do "${CC[@]}" -std=c++17 -c "$f" -o $OUT/o/$(basename "$f" .cpp).o & jobs+=($!); done
for f in shim memory; do "${CC[@]}" -c tile/$f.c -o $OUT/o/$f.o & jobs+=($!); done
"${CC[@]}" -std=c++20 -fno-exceptions -fno-rtti -c "$NATIVE/app_crt.cpp" -o $OUT/o/app_crt.o & jobs+=($!)
rm -f $OUT/o/diag.o
if [ -n "${DIAG:-}" ]; then "${CC[@]}" -w -c $OUT/diag.c -o $OUT/o/diag.o & jobs+=($!); fi
for j in "${jobs[@]}"; do wait "$j"; done
LIBS=$("$SDK/bin/prospero-pkg-config" --libs --static sdl2 freetype2 libcurl libwebpdemux libwebp libavformat libavcodec libswscale libswresample libavutil | tr ' ' '\n' | grep -vE '^-pthread$|^-D|^-lSce|^-lpthread|^-lm$' | awk '!s[$0]++')
"$SDK/bin/prospero-lld" -T tile/layout.ld --gc-sections --no-dependent-libraries --wrap=pthread_create $(printf -- "--wrap=%s " malloc calloc realloc free posix_memalign aligned_alloc strdup fcntl socket) \
    --version-script tile/names.map -Map=$OUT/map.txt -e _start -o $OUT/pie.elf $OUT/o/*.o \
    --start-group build/dav1d/ps5/libdav1d.a $LIBS "$L"/{libc,libc++,libc++abi,libunwind,libpthread,libdl}.a --end-group \
    --as-needed "$L"/{libkernel,libSceLibcInternal,libSceNet,libSceSystemService,libSceUserService,libScePad,libSceAudioOut,libSceVideoOut}.so
if llvm-objdump-18 -d --no-show-raw-insn $OUT/pie.elf | grep -qP '\tsyscall'; then echo "A direct system call is left in the app; the PS5 would close it" >&2; exit 1; fi
$OUT/native-tool link --in $OUT/pie.elf --out $OUT/eboot.elf --stub-dir "$L" --module-sdk 0x02000009 --companion-sdk 0x08050001 --file-name eboot.elf
python3 -I tools/check-tile.py $OUT/eboot.elf
rm -rf $APP; mkdir -p $APP/sce_sys $APP/sce_module
$OUT/native-tool self --sign --in $OUT/eboot.elf --out $APP/eboot.bin --magic 0x1D3D154F
cp $OUT/libc.prx $APP/sce_module/; cp tile/param.json package/sce_sys/icon0.png $APP/sce_sys/; cp -r assets $APP/assets
echo "Built $APP"
