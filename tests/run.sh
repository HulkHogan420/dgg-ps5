#!/usr/bin/env bash
# Builds the laptop copy with extra checks for memory mistakes, then runs the tests: tests/run.sh [name...]
# Such as "tests/run.sh private chat". Without a name it runs all but two: "sites" needs a live stream on every site, and
# "secure" needs a folder of wrong certificates. "login", "away" and "emotes" ask the real sites, so they need the internet.
set -euo pipefail
cd "$(dirname "$(realpath "$0")")/.."
CHECKS="-fsanitize=address,undefined"
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
if ! EXTRA="$CHECKS" bash tools/build.sh laptop &> "$work/build.txt"; then grep error "$work/build.txt"; exit 1; fi
# The threads that load pages keep their connection until the app closes, which isn't a leak.
export ASAN_OPTIONS=detect_leaks=0
parts=$(ls build/laptop/*.o | grep -v /main.o)
flags=$(pkg-config --cflags freetype2 libavformat libavcodec libswscale)
libs="build/dav1d/laptop/libdav1d.a -l:libSDL2-2.0.so.0 -l:libcurl.so.4 $(pkg-config --libs freetype2 libavformat libavcodec libswscale libswresample libavutil libwebpdemux libwebp) -pthread"

one() {
    # shellcheck disable=SC2086 # These are lists.
    if g++ -std=c++17 $CHECKS -Isrc -Ibuild/laptop/include $flags "tests/$1_test.cpp" $parts $libs -o "$work/$1" 2> "$work/$1.txt" && "$work/$1" "$work/$1.picture" &> "$work/$1.txt"; then
        echo "good  $1"
    else
        echo "BAD   $1"
        grep -E "^(BAD|FAIL)|error" "$work/$1.txt" | head -20
        return 1
    fi
}

names=("$@")
if [ $# = 0 ]; then names=(away chat emotes features forward keyboard login private remote update); fi
result=0
jobs=()
# A few at a time, so a laptop stays usable. The two that open the phone's door can't do so at once.
for t in "${names[@]}"; do
    if [ "$t" = remote ]; then continue; fi
    while [ "$(jobs -rp | wc -l)" -ge 4 ]; do sleep 0.2; done
    one "$t" & jobs+=($!)
done
for j in "${jobs[@]}"; do wait "$j" || result=1; done
for t in "${names[@]}"; do if [ "$t" = remote ]; then one remote || result=1; fi; done
exit $result
