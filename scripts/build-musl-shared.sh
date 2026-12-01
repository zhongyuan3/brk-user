#!/bin/bash
# Build a shared riscv64 musl sysroot from an upstream release tree.
#
# The static sysroot in build/musl remains the default for hosted
# programs.  This shared sysroot is optional and provides libc.so,
# dynamic startup objects and the interpreter used by -shared /
# -dynamic-linker links.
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
	CROSS_COMPILE="$CROSS_PREFIX" \
	CFLAGS="-march=rv64gc -mabi=lp64d"
make -j"$(nproc)"
make install
touch "$PREFIX/.stamp"
