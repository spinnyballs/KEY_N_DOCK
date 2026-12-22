#!/bin/bash
# Copy the JLC EDA project "KND key_final" into the repo (project/) and its exports into ../exports.
SRC="C:/Users/spinn/Documents/LCEDA-Pro/projects/KND key_final"; HERE="$(cd "$(dirname "$0")" && pwd)"
rm -rf "$HERE/project" "$HERE/../exports"; mkdir -p "$HERE/project" "$HERE/../exports"
(cd "$SRC" && tar cf - --exclude=./exports .) | (cd "$HERE/project" && tar xf -)
cp -r "$SRC/exports/." "$HERE/../exports/"
