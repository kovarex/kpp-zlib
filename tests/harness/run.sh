#!/bin/bash
# zlib's differential harness, on Linux: zlib.c (this directory) built once with upstream's C zlib (upstream/, with
# unistd.h included as the port's source edit includes it, convert/source-edits.txt) and once converted to kpp with
# this port (src/, the library zlib), both run on the same files: upstream's (upstream/) and inputs/'s PNG files (kpp's
# file icons), whose IDAT streams another encoder deflated. The two outputs must be the same bytes.
#   tests/harness/run.sh [OUT]   (OUT: build/harness; KPP: kpp, else the one on PATH; CC: clang, else KPP_CLANG)
# kpp --release as RELEASE=1. Exit code 0 when the outputs are the same.
set -u
here=$(cd "$(dirname "$0")" && pwd)
port=$(cd "$here/../.." && pwd)
OUT=${1:-$port/build/harness}
KPP=${KPP:-kpp}
CC=${CC:-${KPP_CLANG:-clang}}
upstream=$(ls -d "$port"/upstream/zlib-*/ | head -1)
rm -rf "$OUT"; mkdir -p "$OUT/c" "$OUT/driver" "$OUT/run-c" "$OUT/run-kpp"
OUT=$(cd "$OUT" && pwd)
# The inputs: one list, the same for both builds.
{ ls "$upstream"* ; ls "$here"/inputs/*; } > "$OUT/inputs.txt"
# C: upstream's library and the driver, -O2 as a release build.
for f in "$upstream"*.c; do
  "$CC" -O2 -DNDEBUG -include unistd.h -w -I"$upstream" -c "$f" -o "$OUT/c/$(basename "$f" .c).o" || { echo "zlib: C build of $f failed"; exit 1; }
done
"$CC" -O2 -DNDEBUG -include unistd.h -w -I"$upstream" "$here/zlib.c" "$OUT"/c/*.o -o "$OUT/c-harness" || { echo "zlib: C driver build failed"; exit 1; }
# kpp: the driver converted by C's rules, zlib's names written qualified (zlib::deflate), built with the port.
cp "$here/zlib.c" "$OUT/driver/"
# (converted for this host's platform, Linux or FreeBSD, with the predefined macros of the clang that builds the C:
# the converter's default is Windows', whose long is 32 bits)
case "$(uname -s)" in
  Linux) platform=linux ;;
  FreeBSD) platform=freebsd ;;
  *) echo "zlib: the harness runs on Linux and FreeBSD"; exit 2 ;;
esac
"$CC" -dM -E -x c /dev/null > "$OUT/predefines.txt" || { echo "zlib: $CC -dM -E failed"; exit 1; }
# (the converter gives a C file's main C linkage, which kpp refuses for a program's entry: the driver's main is kpp's;
# and zconf.h's z_off64_t, which names z_off_t on Linux and FreeBSD, is written out at zlib's uses there, no alias of
# the library: the driver's size of it is z_off_t's, as C's is there; kpp 0.2.2125's converter writes it
# `sizeof(z_off64_t)`, today's `sizeof(zlib::z_off64_t)`)
"$KPP" --no-std --quiet --c-sources --convert-platform $platform --convert-predefines "$OUT/predefines.txt" --convert-library zlib "$port/src" --convert "$OUT/converted" --ext .c "$OUT/driver" > "$OUT/convert.txt" 2>&1 || { echo "zlib: driver conversion failed"; tail -20 "$OUT/convert.txt"; exit 1; }
sed -i 's/^extern "C" int main(/int main(/; s/sizeof(\(zlib::\)\?z_off64_t)/sizeof(zlib::z_off_t)/' "$OUT/converted/driver/zlib.kpp"
"$KPP" --quiet --zero-null-warnings ${RELEASE:+--release} --library-root zlib "$port/src" --exe "$OUT/kpp-harness" "$OUT/converted" > "$OUT/kpp-build.txt" 2>&1 || { echo "zlib: kpp build failed"; head -30 "$OUT/kpp-build.txt"; exit 1; }
(cd "$OUT/run-c" && "$OUT/c-harness" "$OUT/inputs.txt" > "$OUT/c-output.txt" 2> "$OUT/c-errors.txt"); cexit=$?
(cd "$OUT/run-kpp" && "$OUT/kpp-harness" "$OUT/inputs.txt" > "$OUT/kpp-output.txt" 2> "$OUT/kpp-errors.txt"); kexit=$?
lines=$(wc -l < "$OUT/c-output.txt")
if cmp -s "$OUT/c-output.txt" "$OUT/kpp-output.txt" && [ $cexit = $kexit ]; then
  echo "zlib: the same $lines lines from C and kpp (exit $cexit), $(wc -l < "$OUT/inputs.txt") input files"
  exit 0
fi
echo "zlib: OUTPUTS DIFFER (exit $cexit and $kexit): $OUT/c-output.txt, $OUT/kpp-output.txt"
diff "$OUT/c-output.txt" "$OUT/kpp-output.txt" | head -20
exit 1
