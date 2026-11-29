#!/bin/bash
# Build a static riscv64 musl sysroot from an upstream release tree.
#
# The source tree is copied into the build directory because musl's
# configure and build write into the source tree.  Keeping the copy means
# the upstream checkout stays pristine and the sysroot can be recreated
# from scratch at any time.
set -euo pipefail

usage()
{
	echo "usage: ${0##*/} <source> <build> <prefix> <cross-prefix>" >&2
	exit 1
}

[[ $# -eq 4 ]] || usage

SRC=$1
BUILD=$2
PREFIX=$3
CROSS_PREFIX=$4

[[ -d $SRC ]] || {
	echo "${0##*/}: missing musl source tree: $SRC" >&2
	exit 1
}

case $BUILD in
/*) ;;
*) BUILD="$(pwd)/$BUILD" ;;
esac
case $PREFIX in
/*) ;;
*) PREFIX="$(pwd)/$PREFIX" ;;
esac

rm -rf "$BUILD" "$PREFIX"
mkdir -p "$BUILD"
cp -a "$SRC"/. "$BUILD"/

cd "$BUILD"
./configure \
	--prefix="$PREFIX" \
	--target=riscv64 \
	--disable-shared \
	CROSS_COMPILE="$CROSS_PREFIX" \
	CFLAGS="-march=rv64gc -mabi=lp64d -fno-pic -fno-pie"
# Pin the target ISA.  The Linux cross compiler's default -march can
# include extensions (notably Zcb) that QEMU's rv64gc CPU does not
# implement; musl's objects must stay within the baseline.
make -j"$(nproc)"
make install

# The on-target brk-cc links programs by looking for a start symbol in
# libc.a.  musl ships _start in a separate crt1.o, so fold the startup
# objects into a dedicated archive.  The generic libc.a stays untouched
# for the host-side musl-gcc wrapper.
cp "$PREFIX/lib/libc.a" "$PREFIX/lib/libc-brk.a"
"${CROSS_PREFIX}ar" rcs "$PREFIX/lib/libc-brk.a" \
	"$PREFIX/lib/crt1.o" \
	"$PREFIX/lib/crti.o" \
	"$PREFIX/lib/crtn.o"

touch "$PREFIX/.stamp"
