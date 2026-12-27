#!/usr/bin/env bash
# Build the pinned public C dependencies in a fresh directory, without downloading anything.
set -euo pipefail
: "${FTLC:?Set FTLC to the absolute path of the adjusted compiler}"
: "${FTLC_DEPS:?Set FTLC_DEPS to a new absolute directory}"
[[ "$FTLC" = /* && "$FTLC_DEPS" = /* && -x "$FTLC" ]] || exit 2
test "$(uname -sm)" = "Linux x86_64"
sha256sum -c <<'HASHES'
9a93b2b7dfdac77ceba5a558a580e74667dd6fede4585b91eefb60f03b72df23  zlib-1.3.1.tar.gz
136d91bc269a9a5785e5f9e980bc76ab57428f604ce3e5a5a90cebc767971cc6  ncurses-6.5.tar.gz
HASHES
mkdir "$FTLC_DEPS"
tar xf zlib-1.3.1.tar.gz -C "$FTLC_DEPS"
tar xf ncurses-6.5.tar.gz -C "$FTLC_DEPS"
cd "$FTLC_DEPS"
# Pull these Linux-specific definitions from the build host's public kernel headers.
printf '%s\n' '#include <linux/mman.h>' | gcc -dM -E -x c - |
awk '$2 == "MADV_DODUMP" || $2 == "MADV_DONTDUMP" {
    printf "#ifndef %s\n%s\n#endif\n", $2, $0
    seen++
}
END { if (seen != 2) exit 1 }' > linux-madvise.h
(
    cd zlib-1.3.1
    "$FTLC" -j 4 -std=c17 -O2 -march=x86-64 -DHAVE_UNISTD_H -I. -c \
        adler32.c compress.c crc32.c deflate.c gzclose.c gzlib.c gzread.c gzwrite.c \
        infback.c inffast.c inflate.c inftrees.c trees.c uncompr.c zutil.c
    ar crs ../libz-ftlc.a ./*.o
)
mkdir ncurses-build
cd ncurses-build
CC="$FTLC" CXX=g++ CFLAGS="-O0 -std=gnu17" ../ncurses-6.5/configure \
    --enable-widec --without-shared --with-cxx --without-cxx-binding --without-ada \
    --without-manpages --without-progs --without-tests --with-normal --without-debug --without-profile
make -j4 -C include
make -j4 -C ncurses
test -s lib/libncursesw.a
if [[ ! -e include/ncurses.h ]]; then ln -s curses.h include/ncurses.h; fi
