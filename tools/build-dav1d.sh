#!/usr/bin/env bash
# Builds dav1d, which opens AVIF pictures, into build/dav1d/<laptop|ps5>/libdav1d.a. Does nothing if it's there already.
# Source: dav1d-1.5.5.tar.xz from https://downloads.videolan.org/pub/videolan/dav1d/1.5.5/, unpacked in ../dav1d.
# Plain C without its hand-written assembly: emotes are tiny, and this needs no other tools.
set -euo pipefail
cd "$(dirname "$(realpath "$0")")/.."
FROM="$(realpath ../dav1d/dav1d-1.5.5)"; KIND="${1:-ps5}"; OUT="build/dav1d/$KIND"
[ -f "$OUT/libdav1d.a" ] && exit 0
if [ "$KIND" = laptop ]; then CC=(gcc -g); else CC=(sh "$(realpath ../ps5-template/tooling/prospero-clang18)" -fPIC -ffunction-sections -fdata-sections -D__PROSPERO__); export PS5_PAYLOAD_SDK="$(realpath ../ps5-toolkit/unpacked/opt/ps5-payload-sdk)"; fi
mkdir -p "$OUT/o"
cat > "$OUT/config.h" <<'C'
#pragma once
#define CONFIG_8BPC 1
#define CONFIG_16BPC 1
#define CONFIG_LOG 0
#define CONFIG_ASM_DEBUG 0
#define HAVE_ASM 0
#define TRIM_DSP_FUNCTIONS 0
#define HAVE_CLOCK_GETTIME 1
#define HAVE_SIGACTION 0
#define HAVE_POSIX_MEMALIGN 1
#define HAVE_MEMALIGN 0
#define HAVE_ALIGNED_ALLOC 0
#define HAVE_DLSYM 0
#define HAVE_SYS_TYPES_H 1
#define HAVE_UNISTD_H 1
#define HAVE_IO_H 0
#define HAVE_PTHREAD_NP_H 0
#define HAVE_GETAUXVAL 0
#define HAVE_ELF_AUX_INFO 0
#define HAVE_PTHREAD_GETAFFINITY_NP 0
#define HAVE_PTHREAD_SETAFFINITY_NP 0
#define HAVE_PTHREAD_SETNAME_NP 0
#define HAVE_PTHREAD_SET_NAME_NP 0
#define HAVE_C11_GENERIC 1
#define ENDIANNESS_BIG 0
#define ARCH_AARCH64 0
#define ARCH_ARM 0
#define ARCH_X86 1
#define ARCH_X86_64 1
#define ARCH_X86_32 0
#define ARCH_PPC64LE 0
#define ARCH_RISCV 0
#define ARCH_RV32 0
#define ARCH_RV64 0
#define ARCH_LOONGARCH 0
#define ARCH_LOONGARCH32 0
#define ARCH_LOONGARCH64 0
C
echo '#define DAV1D_VERSION "1.5.5"' > "$OUT/vcs_version.h"
CC+=(-std=c11 -O2 -w -D_GNU_SOURCE -DNDEBUG -fvisibility=hidden -I"$OUT" -I"$FROM" -I"$FROM/include" -I"$FROM/include/dav1d")
export FROM OUT
todo=()
for f in "$FROM"/src/*.c; do
    n=$(basename "$f" .c)
    case $n in
        *_tmpl) todo+=("$n 8" "$n 16");;
        *) todo+=("$n");;
    esac
done
build() { local out=$1; shift; "$@" || { echo "failed: $out" >&2; return 1; }; }
jobs=()
for t in "${todo[@]}"; do
    read -r n bits <<< "$t"
    while [ "$(jobs -rp | wc -l)" -ge "$(nproc)" ]; do wait -n || exit 1; done
    build "$n$bits" "${CC[@]}" ${bits:+-DBITDEPTH=$bits} -c "$FROM/src/$n.c" -o "$OUT/o/$n${bits:-}.o" &
    jobs+=($!)
done
for j in "${jobs[@]}"; do wait "$j"; done
ar rcs "$OUT/part.a" "$OUT"/o/*.o
mv "$OUT/part.a" "$OUT/libdav1d.a"
echo "Built $OUT/libdav1d.a"
