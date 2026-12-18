#!/bin/sh
# Save-safety regression test for the NoteCase document library.
# Builds the real src/lib code against a tiny GTK stand-in (stub/gtk/gtk.h,
# needs only glib and pango development files) and checks that write errors
# and stale .part files can never lose or corrupt a saved document.
# Usage: sh tests/save-safety/run.sh      (from the package root)
set -e
HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/../.." && pwd)"
OUT="$(mktemp -d /tmp/notecase-save-test.XXXXXX)"
trap 'rm -rf "$OUT"' EXIT
FLAGS="-w -O1 -DSHA1_LITTLE_ENDIAN -DORDER_DCBA -I $HERE/stub -I $ROOT/src -I $ROOT/src/lib $(pkg-config --cflags glib-2.0 gobject-2.0 pango)"
for f in "$ROOT"/src/lib/*.cpp "$HERE/harness.cpp"; do
    g++ -fpermissive -std=gnu++11 $FLAGS -c "$f" -o "$OUT/$(basename "$f").o"
done
for f in "$ROOT"/src/lib/zlib/*.c; do
    gcc $FLAGS -c "$f" -o "$OUT/$(basename "$f").o"
done
# GUI-only symbols that the tests never reach are left unresolved on purpose.
g++ -no-pie -Wl,--unresolved-symbols=ignore-all "$OUT"/*.o -o "$OUT/harness" \
    $(pkg-config --libs glib-2.0 gobject-2.0) 2>/dev/null
mkdir "$OUT/data"
"$OUT/harness" "$OUT/data"
