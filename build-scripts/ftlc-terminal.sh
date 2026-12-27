#!/usr/bin/env bash
# Experimental x86-64 Linux terminal build. Use a disposable checkout.
set -euo pipefail
cd "$(dirname "$0")/.."
: "${FTLC:?Set FTLC to the absolute path of the adjusted compiler}"
: "${FTLC_DEPS:?Set FTLC_DEPS to the absolute path of the prepared dependencies}"
[[ "$FTLC" = /* && "$FTLC_DEPS" = /* ]] || { echo "Use absolute paths" >&2; exit 2; }
deps=$FTLC_DEPS
z=$deps/zlib-1.3.1
nc=$deps/ncurses-build
for file in "$FTLC" "$z/zlib.h" "$nc/include/ncurses.h" "$deps/linux-madvise.h" \
            "$deps/libz-ftlc.a" "$nc/lib/libncursesw.a"; do
    test -f "$file" || { echo "Missing input: $file" >&2; exit 2; }
done
"$FTLC" --version
args=(make -f Makefile -f build-scripts/ftlc.mk -j4 --output-sync=target
    "CC=$FTLC -I$z -I$nc/include"
    "CXX=$FTLC -I$z -I$nc/include -I$deps -Wno-error=padding -Wno-error=unused-result"
    "LD=$FTLC -j 4 -O2 -g1 -fno-omit-frame-pointer"
    "LDFLAGS=$deps/libz-ftlc.a $nc/lib/libncursesw.a -lpthread"
    ODIR=obj/ftlc TILES=0 SOUND=0 LOCALIZE=0 LINTJSON=0 ASTYLE=0 TESTS=0 CCACHE=0 PCH=0 RELEASE=1)
"${args[@]}" version prefix
"${args[@]}" "${@:-ftlc-terminal}"
