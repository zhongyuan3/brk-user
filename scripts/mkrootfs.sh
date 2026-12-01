#!/bin/bash

set -euo pipefail

usage()
{
	echo "usage: ${0##*/} <output-rootfs.img>" >&2
	exit 1
}

[[ $# -eq 1 ]] || usage
IMG=$1
case $IMG in
/*) ;;
*) IMG="$(pwd)/$IMG" ;;
esac

SCRIPT_DIR=$(cd "$(dirname "$0")" && pwd)
USER_ROOT=$(cd "$SCRIPT_DIR/.." && pwd)
BUILD_ROOT=${BUILD_ROOT:-"$USER_ROOT/build"}
case $BUILD_ROOT in
/*) ;;
*) BUILD_ROOT="$USER_ROOT/$BUILD_ROOT" ;;
esac
# The userland build type selects the variant subdirectory the same way
# the Makefile does, so debug and release binaries never mix in one
# image.
BUILD=${BUILD:-debug}
VARIANT_ROOT="$BUILD_ROOT/$BUILD"
BIN_DIR="$VARIANT_ROOT/bin"
ROOTFS_TREE="$BUILD_ROOT/rootfs-tree"

KERNEL_ROOT=${KERNEL_ROOT:-"$USER_ROOT/../brk"}
TOOLS_ROOT=${TOOLS_ROOT:-"$USER_ROOT/../brk-tools"}
case $KERNEL_ROOT in
/*) ;;
*) KERNEL_ROOT="$USER_ROOT/$KERNEL_ROOT" ;;
esac
case $TOOLS_ROOT in
/*) ;;
*) TOOLS_ROOT="$USER_ROOT/$TOOLS_ROOT" ;;
esac

if [[ ! -d $TOOLS_ROOT ]]; then
	echo "${0##*/}: missing directory: $TOOLS_ROOT" >&2
	echo "Set TOOLS_ROOT if your layout differs." >&2
	exit 1
fi

BRKFS=$TOOLS_ROOT/brkfs
if [[ ! -x $BRKFS ]]; then
	make -C "$TOOLS_ROOT"
fi
[[ -x $BRKFS ]] || {
	echo "${0##*/}: expected host tool: $BRKFS" >&2
	exit 1
}
if ! "$BRKFS" ln --help >/dev/null 2>&1; then
	echo "${0##*/}: brkfs does not support 'ln'; rebuild brk-tools" >&2
	exit 1
fi

make -C "$USER_ROOT" KERNEL_ROOT="$KERNEL_ROOT" BUILD_ROOT="$BUILD_ROOT" \
	BUILD="$BUILD" \
	${CROSS_COMPILE:+CROSS_COMPILE="$CROSS_COMPILE"} \
	${MUSL_CROSS_COMPILE:+MUSL_CROSS_COMPILE="$MUSL_CROSS_COMPILE"} \
	${LIBGCC:+LIBGCC="$LIBGCC"} all

if [[ ! -x $BIN_DIR/init ]]; then
	echo "${0##*/}: userland binaries not found under $BIN_DIR" >&2
	echo "Build them first: make -C $USER_ROOT all" >&2
	exit 1
fi

BLOCK_SIZE=4096
BLOCK_COUNT=8192
INODE_COUNT=1024

mkdir -p "$(dirname "$IMG")"
rm -f "$IMG"
dd if=/dev/zero of="$IMG" bs=$BLOCK_SIZE count=$BLOCK_COUNT status=none
"$BRKFS" mkfs -bs $BLOCK_SIZE -I $INODE_COUNT "$IMG"

# Build a small FHS-style directory skeleton.  Git cannot track empty
# directories, so create them here and copy them into the image.
rm -rf "$ROOTFS_TREE"
mkdir -p "$ROOTFS_TREE"/{bin,sbin,etc,home,root,tmp,boot,dev,proc,sys}
mkdir -p "$ROOTFS_TREE"/run/lock
mkdir -p "$ROOTFS_TREE"/run/shm
mkdir -p "$ROOTFS_TREE"/{mnt,media,opt,srv,lib,lib64}
mkdir -p "$ROOTFS_TREE"/usr/{bin,sbin,lib,include,share}
mkdir -p "$ROOTFS_TREE"/usr/local/{bin,sbin,lib,include,share}
mkdir -p "$ROOTFS_TREE"/usr/share/doc/brk
mkdir -p "$ROOTFS_TREE"/var/{log,tmp,spool,cache,lib}

# FHS: world-writable scratch directories with the sticky bit.
chmod 1777 "$ROOTFS_TREE/tmp" "$ROOTFS_TREE/var/tmp" "$ROOTFS_TREE/run/shm"

for d in bin sbin etc home root tmp boot dev proc sys run mnt media opt srv \
	 lib lib64 usr var; do
	"$BRKFS" cp -r --parents "$ROOTFS_TREE/$d" "/$d" "$IMG"
done

# The command tree mirrors the root filesystem: every single source
# file or directory under bin/, usr/bin/ and sbin/ is a command, and
# its location is its install path.  There is no packaging whitelist.
install_cmds()
{
	local entry name

	for entry in "$USER_ROOT/$1"/*; do
		name=$(basename "$entry")
		if [[ $name == *.c ]]; then
			name=${name%.c}
		elif [[ ! -d $entry ]]; then
			continue
		fi
		# A source directory may be deliberately absent from the default
		# build (currently brk-test while its suites are ported).
		[[ -x $BIN_DIR/$name ]] || continue
		"$BRKFS" cp --parents "$BIN_DIR/$name" "$2/$name" "$IMG"
	done
}

install_cmds bin /bin
install_cmds sbin /sbin
install_cmds usr/bin /usr/bin

# The real compiler and shell commands carry the brk- prefix and live in
# /usr/bin.  Keep the conventional command names as symlinks so scripts,
# shebang lines and existing documentation keep working.
"$BRKFS" ln -s /usr/bin/brk-cc /bin/cc "$IMG"
"$BRKFS" ln -s /usr/bin/brk-cpp /bin/cpp "$IMG"
"$BRKFS" ln -s /usr/bin/brk-cc1 /bin/cc1 "$IMG"
"$BRKFS" ln -s /usr/bin/brk-as /bin/as "$IMG"
"$BRKFS" ln -s /usr/bin/brk-ld /bin/ld "$IMG"
"$BRKFS" ln -s /usr/bin/brk-sh /bin/sh "$IMG"

# `[` is a second name for the test command, as on classic Unix.
"$BRKFS" ln -s /bin/test '/bin/[' "$IMG"

# The Lua interpreter is vendored under vendor/lua-5.5.1, organized by
# origin rather than by install location; it installs under /usr/bin.
"$BRKFS" cp --parents "$BIN_DIR/lua" "/usr/bin/lua" "$IMG"

if [[ -d $USER_ROOT/etc ]]; then
	# Stage /etc through the build tree so packaging never mutates a
	# tracked source file: shadow holds password hashes and must be
	# root-only in the image, but the checkout keeps its own mode.
	rm -rf "$ROOTFS_TREE/etc"
	cp -r "$USER_ROOT/etc" "$ROOTFS_TREE/etc"
	[[ -f $ROOTFS_TREE/etc/shadow ]] && chmod 0600 "$ROOTFS_TREE/etc/shadow"
	"$BRKFS" cp -r --parents "$ROOTFS_TREE/etc" "/etc" "$IMG"
fi

if [[ -d $USER_ROOT/tests ]]; then
	"$BRKFS" cp -r "$USER_ROOT/tests" "/home/tests" "$IMG"
fi

# GCC-built object for the cross-compiler ABI test; the on-target cc
# compiles the other half and links the two inside BRK.
if [[ -f $VARIANT_ROOT/tests/abi_gcc.o ]]; then
	"$BRKFS" cp "$VARIANT_ROOT/tests/abi_gcc.o" \
		"/home/tests/abi_gcc.o" "$IMG"
fi

# libc tests are built as normal library-linked executables; install
# those alongside their sources so they can be run directly inside BRK.
if [[ -d $VARIANT_ROOT/tests/libc ]]; then
	for test_bin in "$VARIANT_ROOT"/tests/libc/*; do
		[[ -f $test_bin ]] || continue
		"$BRKFS" cp "$test_bin" \
			"/home/tests/libc/${test_bin##*/}" "$IMG"
	done
fi

# On-target toolchain: install musl's complete header tree, then the
# BRK-specific headers (brk/*, libbrkcc.h) that are not part
# of musl.  The kernel UAPI headers provide <uapi/...> for the few
# BRK-specific structures.
rm -rf "$ROOTFS_TREE/usr/include"
mkdir -p "$ROOTFS_TREE/usr/include"
cp -a "$BUILD_ROOT/musl/include/." "$ROOTFS_TREE/usr/include/"
mkdir -p "$ROOTFS_TREE/usr/include/brk"
cp "$USER_ROOT/usr/include/brk/"*.h "$ROOTFS_TREE/usr/include/brk/"
cp "$USER_ROOT/usr/include/libbrkcc.h" "$ROOTFS_TREE/usr/include/"
if [[ -d $BUILD_ROOT/include/uapi ]]; then
	cp -a "$BUILD_ROOT/include/uapi" "$ROOTFS_TREE/usr/include/uapi"
fi
"$BRKFS" cp -r --parents "$ROOTFS_TREE/usr/include" "/usr/include" "$IMG"

# Install stripped static archives so the on-target cc can link hosted
# programs (the default) with libc and libgcc.  Debug information is useless
# in the image and would not fit.
OBJCOPY=${CROSS_COMPILE:+${CROSS_COMPILE}objcopy}
if [[ -z ${OBJCOPY:-} ]]; then
	OBJCOPY=riscv64-unknown-elf-objcopy
fi
if ! command -v "$OBJCOPY" >/dev/null 2>&1; then
	OBJCOPY=objcopy
fi

install_static_lib()
{
	local src=$1 dest=$2 name
	[[ -f $src ]] || return 0
	name=${dest##*/}
	"$OBJCOPY" --strip-debug "$src" "$ROOTFS_TREE/$name"
	"$BRKFS" cp --parents "$ROOTFS_TREE/$name" "$dest" "$IMG"
}

install_static_lib "$BUILD_ROOT/musl/lib/libc-brk.a" "/usr/lib/libc.a"

LIBGCC_A=
MUSL_CROSS_COMPILE=${MUSL_CROSS_COMPILE:-riscv64-linux-gnu-}
MUSL_SHARED_DIR=${MUSL_SHARED_DIR:-}
# Prefer the kernel toolchain's libgcc.  Some Linux-target libgcc builds use
# Zbb/Zicond instructions that the QEMU rv64 CPU does not implement, which
# makes printf's long-double helpers trap at runtime.
for CC_CANDIDATE in "${CROSS_COMPILE:+${CROSS_COMPILE}gcc}" \
		    "${MUSL_CROSS_COMPILE}gcc"; do
	[[ -n $CC_CANDIDATE ]] || continue
	command -v "$CC_CANDIDATE" >/dev/null 2>&1 || continue
	CANDIDATE=$("$CC_CANDIDATE" -march=rv64gc -mabi=lp64d \
		-print-file-name=libgcc.a 2>/dev/null || true)
	if [[ -f ${CANDIDATE:-} ]]; then
		LIBGCC_A=$CANDIDATE
		break
	fi
done
if [[ -f ${LIBGCC_A:-} ]]; then
	install_static_lib "$LIBGCC_A" "/usr/lib/libgcc.a"
fi

# Optional shared musl sysroot for -shared and -dynamic-linker links.
# Build it with `make musl-shared` and rerun `make rootfs`.
if [[ -n $MUSL_SHARED_DIR && -f $MUSL_SHARED_DIR/lib/libc.so ]]; then
	mkdir -p "$ROOTFS_TREE/usr/lib" "$ROOTFS_TREE/lib"
	cp "$MUSL_SHARED_DIR/lib/libc.so" "$ROOTFS_TREE/lib/libc.so"
	cp "$MUSL_SHARED_DIR/lib/libc.so" "$ROOTFS_TREE/usr/lib/libc.so"
	cp "$MUSL_SHARED_DIR/lib/crt1.o" "$ROOTFS_TREE/usr/lib/crt1.o"
	"$BRKFS" cp --parents "$ROOTFS_TREE/lib/libc.so" "/lib/libc.so" "$IMG"
	"$BRKFS" cp --parents "$ROOTFS_TREE/usr/lib/libc.so" \
		"/usr/lib/libc.so" "$IMG"
	"$BRKFS" cp --parents "$ROOTFS_TREE/usr/lib/crt1.o" \
		"/usr/lib/crt1.o" "$IMG"
	"$BRKFS" ln -s /lib/libc.so /lib/ld-musl-riscv64.so.1 "$IMG"
fi

for doc in README.md README.cn.md LICENSE; do
	if [[ -f $KERNEL_ROOT/$doc ]]; then
		"$BRKFS" cp --parents "$KERNEL_ROOT/$doc" \
			"/usr/share/doc/brk/$doc" "$IMG"
	fi
done
