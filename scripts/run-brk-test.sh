#!/bin/sh
# Boot BRK in QEMU, run brk-test, and report whether the run passed.
set -eu

SCRIPT_DIR=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
USER_ROOT=$(CDPATH= cd -- "$SCRIPT_DIR/.." && pwd)
KERNEL_ROOT=${KERNEL_ROOT:-"$USER_ROOT/../brk"}
CROSS_COMPILE=${CROSS_COMPILE:-riscv64-unknown-elf-}
BOOT_DELAY=${BOOT_DELAY:-6}
RUN_TIME=${RUN_TIME:-120}
TARGET=${1:-all}

if [ "$#" -gt 0 ]; then
	shift
fi

LOG=$(mktemp "${TMPDIR:-/tmp}/brk-test.XXXXXX")
trap 'rm -f "$LOG"' EXIT INT TERM

cd "$USER_ROOT"
set +e
{
	sleep "$BOOT_DELAY"
	printf '/usr/bin/brk-test %s' "$TARGET"
	for arg in "$@"; do
		printf ' %s' "$arg"
	done
	printf '\n'
	sleep "$RUN_TIME"
	printf 'exit\n'
	sleep 5
} | timeout $((BOOT_DELAY + RUN_TIME + 20)) \
	make run CROSS_COMPILE="$CROSS_COMPILE" KERNEL_ROOT="$KERNEL_ROOT" 2>&1 | tee "$LOG"
set -e

if grep -q '^not ok ' "$LOG"; then
	echo "brk-test: TAP failure detected" >&2
	exit 1
fi
if grep -qE '^[0-9]+ suite\(s\), 0 failed' "$LOG"; then
	exit 0
fi
echo "brk-test: no successful result found in QEMU output" >&2
exit 1
