#!/bin/bash
# Copy the native JLC EDA project + exports into the repo (for the laptop / git history).
SRC="C:/Users/spinn/Documents/LCEDA-Pro/projects/KND dev_board_mod"
DST="$(cd "$(dirname "$0")/.." && pwd)"
rm -rf "$DST/jlceda/project" "$DST/exports"; mkdir -p "$DST/jlceda/project" "$DST/exports"
(cd "$SRC" && tar cf - --exclude=./exports .) | (cd "$DST/jlceda/project" && tar xf -)
cp -r "$SRC/exports/." "$DST/exports/"
du -sh "$DST/jlceda/project" "$DST/exports"
