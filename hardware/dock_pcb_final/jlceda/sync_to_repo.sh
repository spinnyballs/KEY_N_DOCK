#!/bin/bash
# Copy the JLC EDA project "KND dock_final" into the repo (project/) and its exports into ../exports.
SRC="C:/Users/spinn/Documents/LCEDA-Pro/projects/KND dock_final"; HERE="$(cd "$(dirname "$0")" && pwd)"
rm -rf "$HERE/project"; mkdir -p "$HERE/project" "$HERE/../exports"
(cd "$SRC" && tar cf - --exclude=./exports .) | (cd "$HERE/project" && tar xf -)
cp -r "$SRC/exports/." "$HERE/../exports/"
du -sh "$HERE/project" "$HERE/../exports"
