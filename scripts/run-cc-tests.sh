#!/bin/sh
# Boot BRK in QEMU and exercise the on-target cc test sources.
#
# Usage:
#   scripts/run-cc-tests.sh [source.c ...]
#
# With no arguments, every tests/cc/*.c that looks like a standalone test is
# used.  The command sequence is installed as a shell script inside the image
# and run in one go: interactive console input is only used to start it, which
# avoids the guest line editor dropping lines while a compile is running.
set -eu

SCRIPT_DIR=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
USER_ROOT=$(CDPATH= cd -- "$SCRIPT_DIR/.." && pwd)
KERNEL_ROOT=${KERNEL_ROOT:-"$USER_ROOT/../brk"}
CROSS_COMPILE=${CROSS_COMPILE:-riscv64-unknown-elf-}
BOOT_DELAY=${BOOT_DELAY:-8}
RUN_TIME=${RUN_TIME:-3600}
BUILD=${BUILD:-debug}
BUILD_ROOT=${BUILD_ROOT:-"$USER_ROOT/build"}
ROOTFS_IMG=${ROOTFS_IMG:-"$BUILD_ROOT/$BUILD/rootfs.img"}
TOOLS_ROOT=${TOOLS_ROOT:-"$USER_ROOT/../brk-tools"}
BRKFS=${BRKFS:-"$TOOLS_ROOT/brkfs"}

cd "$USER_ROOT"

if [ "$#" -gt 0 ]; then
	SOURCES=$*
else
	SOURCES=
	for f in "$USER_ROOT"/tests/cc/*.c; do
		base=${f##*/}
		case "$base" in
		multi_*.c|link_multi_*.c|hosted*.c|abi_cross.c|\
		c99_inline_b.c|gnu_pic.c|dyn_shared.c|gnu_tls_dynamic.c)
			continue ;;
		esac
		grep -qE '(^|[^A-Za-z0-9_])main[[:space:]]*\(' "$f" || continue
		SOURCES="$SOURCES tests/cc/$base"
	done
fi

# Build the image before opening the serial pipe.  Otherwise the producer can
# queue console input while the rootfs is still being generated.
make -s -j4 KERNEL_ROOT="$KERNEL_ROOT" CROSS_COMPILE="$CROSS_COMPILE" \
	BUILD="$BUILD" BUILD_ROOT="$BUILD_ROOT" ROOTFS_IMG="$ROOTFS_IMG" \
	rootfs kernel >/dev/null

if [ ! -x "$BRKFS" ]; then
	echo "cc-tests: missing host tool: $BRKFS" >&2
	exit 1
fi

LOG=$(mktemp "${TMPDIR:-/tmp}/cc-tests.XXXXXX")
FIFO=$(mktemp -u "${TMPDIR:-/tmp}/cc-tests-fifo.XXXXXX")
GUEST_SCRIPT=$(mktemp "${TMPDIR:-/tmp}/cc-tests-script.XXXXXX")
trap 'rm -f "$LOG" "$FIFO" "$GUEST_SCRIPT"' EXIT INT TERM
mkfifo "$FIFO"

{
	echo 'echo __CC_SUITE_START__'
	for src in $SOURCES; do
		base=${src##*/}
		name=${base%.c}
		echo "echo === $name"
		echo "cc -ffreestanding /home/tests/cc/$name.c -o /tmp/$name"
		case "$name" in
		io) echo "/tmp/$name hello" ;;
		*) echo "/tmp/$name" ;;
		esac
	done
	echo 'echo === multi'
	echo 'cc -ffreestanding /home/tests/cc/multi_a.c /home/tests/cc/multi_b.c -o /tmp/multi'
	echo '/tmp/multi'
	echo 'cc -ffreestanding -c /home/tests/cc/multi_a.c -o /tmp/a.o'
	echo 'cc -ffreestanding -c /home/tests/cc/multi_b.c -o /tmp/b.o'
	echo 'cc -ffreestanding /tmp/a.o /tmp/b.o -o /tmp/multi_obj'
	echo '/tmp/multi_obj'
	echo 'echo === link_multi'
	echo 'cc -ffreestanding /home/tests/cc/link_multi_a.c /home/tests/cc/link_multi_b.c -o /tmp/link_multi'
	echo '/tmp/link_multi'
	echo 'echo === modes'
	echo 'cc -S /home/tests/cc/hello.c -o /tmp/hello.s'
	echo 'cc -c /home/tests/cc/hello.c -o /tmp/hello.o'
	echo 'echo === abi_cross'
	echo 'cc -ffreestanding /home/tests/cc/abi_cross.c /home/tests/abi_gcc.o -o /tmp/abi_cross'
	echo '/tmp/abi_cross'
	echo 'echo === hosted'
	echo 'cc /home/tests/cc/hosted.c -o /tmp/hosted'
	echo '/tmp/hosted'
	echo 'cc /home/tests/cc/hosted_libc.c -o /tmp/hosted_libc'
	echo '/tmp/hosted_libc'
	echo 'cc /home/tests/cc/hosted_builtins.c -o /tmp/hosted_builtins'
	echo '/tmp/hosted_builtins'
	echo 'echo __CC_SUITE_DONE__'
} >"$GUEST_SCRIPT"

"$BRKFS" cp "$GUEST_SCRIPT" /tmp/cc-suite.sh "$ROOTFS_IMG"

# Start QEMU with the FIFO as stdin.  Keep the output in LOG and echo it as it
# arrives so the caller sees compiler diagnostics immediately.
(make run CROSS_COMPILE="$CROSS_COMPILE" KERNEL_ROOT="$KERNEL_ROOT" \
	BUILD="$BUILD" BUILD_ROOT="$BUILD_ROOT" ROOTFS_IMG="$ROOTFS_IMG" \
	<"$FIFO" 2>&1 | tee "$LOG") &
RUN_PID=$!

exec 3>"$FIFO"
sleep "$BOOT_DELAY"
printf '\n' >&3

# Wait for a line the guest has printed, resending the command if the line
# editor lost the final newline or the whole line.
wait_for()
{
	pattern=$1
	command=$2
	timeout=$3
	start=$(date +%s)
	last_send=$start

	printf '%s\n\n' "$command" >&3
	while ! grep -q "^$pattern" "$LOG" 2>/dev/null; do
		now=$(date +%s)
		if ! kill -0 "$RUN_PID" 2>/dev/null; then
			echo "cc-tests: guest exited while waiting for $pattern" >&2
			exit 1
		fi
		if [ "$now" -ge $((start + timeout)) ]; then
			echo "cc-tests: timed out waiting for $pattern" >&2
			exit 1
		fi
		if [ $((now - last_send)) -ge 2 ]; then
			printf '\n' >&3
			if [ $((now - last_send)) -ge 6 ]; then
				printf '%s\n\n' "$command" >&3
				last_send=$now
			fi
		fi
		sleep 0.2
	done
}

wait_for READY 'echo READY' 20
wait_for __CC_SUITE_START__ 'sh /tmp/cc-suite.sh' 20

DEADLINE=$(( $(date +%s) + RUN_TIME ))
while ! grep -q '^__CC_SUITE_DONE__' "$LOG" 2>/dev/null; do
	if ! kill -0 "$RUN_PID" 2>/dev/null; then
		break
	fi
	if [ "$(date +%s)" -ge "$DEADLINE" ]; then
		echo "cc-tests: timed out waiting for the guest" >&2
		break
	fi
	sleep 1
done

# Ctrl-A x is the nographic monitor escape that terminates QEMU once the
# guest has actually finished the queued work.
printf '\001x' >&3 2>/dev/null || true
exec 3>&-
wait "$RUN_PID" 2>/dev/null || true

if ! grep -q '^__CC_SUITE_DONE__' "$LOG"; then
	echo "cc-tests: guest did not report completion" >&2
	tail -20 "$LOG" >&2 || true
	exit 1
fi
if grep -q '^cc: ' "$LOG"; then
	echo "cc-tests: compiler diagnostic detected" >&2
	exit 1
fi
if grep -qE 'Segmentation fault|Illegal instruction|Kernel panic|panic:' "$LOG"; then
	echo "cc-tests: guest failure detected" >&2
	exit 1
fi
exit 0
