#!/usr/bin/env bash
# Copies the tile app to the PS5 and checks every file: tools/send.sh <PS5 address>
set -euo pipefail
cd "$(dirname "$(realpath "$0")")/../dist"
F="ftp://$1:2121/data/homebrew"; I=PPSA93947; BACK=$(mktemp -d)
LIST="$(find $I -type f ! -name param.json ! -name eboot.bin) $I/eboot.bin $I/sce_sys/param.json"
for f in $LIST; do curl -sS --max-time 90 --ftp-create-dirs -T "$f" "$F/$f"; done
for f in $LIST; do curl -sS --max-time 90 "$F/$f" -o "$BACK/x"; cmp "$f" "$BACK/x"; done
echo "All $(echo $LIST | wc -w) files copied and identical"; rm -rf "$BACK"
