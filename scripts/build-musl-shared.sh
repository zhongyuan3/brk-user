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

[[ $# -eq 4 || $# -eq 5 ]] || usage

SRC=$1
BUILD=$2
PREFIX=$3
CROSS_PREFIX=$4
LIBGCC_PREFIX=${5:-}

# Prefer the kernel toolchain's libgcc when linking libc.so.  A
# Linux-target libgcc may contain Zbb/Zicond instructions that the QEMU
# rv64 CPU does not implement.
LIBCC_ARGS=
for CC_CANDIDATE in "${LIBGCC_PREFIX:+${LIBGCC_PREFIX}gcc}" \
		    riscv64-unknown-elf-gcc; do
	[[ -n $CC_CANDIDATE ]] || continue
	command -v "$CC_CANDIDATE" >/dev/null 2>&1 || continue
	LIBGCC_A=$("$CC_CANDIDATE" -march=rv64gc -mabi=lp64d \
		-print-file-name=libgcc.a 2>/dev/null || true)
	LIBGCC_EH=$("$CC_CANDIDATE" -march=rv64gc -mabi=lp64d \
		-print-file-name=libgcc_eh.a 2>/dev/null || true)
	if [[ -f ${LIBGCC_A:-} ]]; then
		LIBCC_ARGS="LIBCC=$LIBGCC_A"
		[[ -f ${LIBGCC_EH:-} ]] && LIBCC_ARGS="$LIBCC_ARGS $LIBGCC_EH"
		break
	fi
done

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
	CFLAGS="-march=rv64gc -mabi=lp64d" $LIBCC_ARGS
make -j"$(nproc)"
make install
touch "$PREFIX/.stamp"
