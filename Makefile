BUILD_ROOT ?= build
# Normalize once: the build-flag signature embeds -I$(BUILD_ROOT)/include,
# and scripts/mkrootfs.sh re-enters make with an absolute BUILD_ROOT.  A
# single canonical spelling keeps that signature stable across direct
# makes and script re-entries, so the two never invalidate each other.
BUILD_ROOT := $(abspath $(BUILD_ROOT))
# Userland build type, mirroring the kernel's BUILD knob: debug binaries
# carry full debug information, release binaries are optimized for size.
# Objects, programs and the rootfs image live under BUILD_ROOT/$(BUILD) so
# the variants never overwrite each other.
BUILD ?= debug
USER_BUILD_ROOT ?= $(BUILD_ROOT)/$(BUILD)
OBJDIR := $(USER_BUILD_ROOT)/obj
BINDIR := $(USER_BUILD_ROOT)/bin

ifeq ($(V),1)
Q :=
else
Q := @
endif

# The hooks target only touches Git configuration and must not require a
# cross compiler.
ifneq ($(MAKECMDGOALS),hooks)
ifndef CROSS_COMPILE
# Prefer the bare-metal toolchain.  Some riscv64-linux-gnu libgcc builds use
# Zcb instructions (e.g. c.lbu), which the QEMU rv64 CPU does not implement.
CROSS_COMPILE := $(shell \
if riscv64-unknown-elf-objdump -i 2>&1 | grep 'elf64-big' > /dev/null 2>&1; \
then echo 'riscv64-unknown-elf-'; \
elif riscv64-elf-objdump -i 2>&1 | grep 'elf64-big' > /dev/null 2>&1; \
then echo 'riscv64-elf-'; \
elif riscv64-none-elf-objdump -i 2>&1 | grep 'elf64-big' > /dev/null 2>&1; \
then echo 'riscv64-none-elf-'; \
elif riscv64-linux-gnu-objdump -i 2>&1 | grep 'elf64-big' > /dev/null 2>&1; \
then echo 'riscv64-linux-gnu-'; \
elif riscv64-unknown-linux-gnu-objdump -i 2>&1 | grep 'elf64-big' > /dev/null 2>&1; \
then echo 'riscv64-unknown-linux-gnu-'; \
else echo "***" 1>&2; \
echo "*** Error: Cross compiler not found" 1>&2; \
echo "***" 1>&2; \
exit 1; \
fi)
endif
endif

KERNEL_ROOT ?= ../brk
KERNEL_ARCH ?= riscv
KERNEL_BUILD ?= debug
KERNEL_BUILD_ROOT ?= $(KERNEL_ROOT)/build/$(KERNEL_ARCH)/$(KERNEL_BUILD)
KERNEL_ELF := $(KERNEL_BUILD_ROOT)/brk
KERNEL_MAKE_ARGS ?=

# musl is built separately from the kernel and from the in-tree command
# sources.  It needs a Linux-targeting compiler because its startup and
# syscall stubs implement the Linux ABI; the bare-metal toolchain used by
# the old libc cannot link it.
MUSL_SRC ?= ../musl-1.2.6
MUSL_CROSS_COMPILE ?= $(shell \
if command -v riscv64-linux-gnu-gcc >/dev/null 2>&1; then \
	echo riscv64-linux-gnu-; \
elif command -v riscv64-unknown-linux-gnu-gcc >/dev/null 2>&1; then \
	echo riscv64-unknown-linux-gnu-; \
else \
	echo riscv64-linux-gnu-; \
fi)
MUSL_DIR := $(BUILD_ROOT)/musl
MUSL_SRC_COPY := $(BUILD_ROOT)/musl-src
MUSL_STAMP := $(MUSL_DIR)/.stamp
MUSL_CC := $(MUSL_DIR)/bin/musl-gcc
MUSL_INC := $(MUSL_DIR)/include

UAPI_SRC := $(KERNEL_ROOT)/include/uapi
UAPI_ARCH_SRC := $(KERNEL_ROOT)/arch/$(KERNEL_ARCH)/include/uapi
UAPI_DIR := $(BUILD_ROOT)/include/uapi
UAPI_STAMP := $(UAPI_DIR)/.stamp
UAPI_HEADERS := $(shell find $(UAPI_SRC) -name '*.h' -print 2>/dev/null)
UAPI_ARCH_HEADERS := $(shell find $(UAPI_ARCH_SRC) -name '*.h' -print \
	2>/dev/null)

ROOTFS_IMG ?= $(USER_BUILD_ROOT)/rootfs.img
MKROOTFS := scripts/mkrootfs.sh
M ?= 128M
SMP ?= 3
QEMU ?= qemu-system-riscv64
GDB ?= $(shell command -v gdb-multiarch >/dev/null 2>&1 && echo gdb-multiarch || echo $(CROSS_COMPILE)gdb)
EXTRA_QEMU_OPTS ?=

# Inputs that determine the rootfs contents.  Rebuild the image when the
# packaging script, userland sources, headers or binaries change.
ROOTFS_DEPS := $(MKROOTFS) Makefile $(UAPI_HEADERS) $(UAPI_ARCH_HEADERS) \
	$(wildcard $(BINDIR)/*) \
	$(shell find bin sbin usr etc tests vendor user.ld.S -type f \
		2>/dev/null)

QEMU_OPTS += -machine virt -nographic
QEMU_OPTS += -m $(M)
QEMU_OPTS += -smp $(SMP)
QEMU_OPTS += -bios default
QEMU_OPTS += -drive file=$(ROOTFS_IMG),if=none,format=raw,id=x0
QEMU_OPTS += -device virtio-blk-device,drive=x0,bus=virtio-mmio-bus.0
QEMU_OPTS += -global virtio-mmio.force-legacy=false
QEMU_OPTS += -netdev user,id=net0
QEMU_OPTS += -device virtio-net-device,netdev=net0,bus=virtio-mmio-bus.1
QEMU_OPTS += $(EXTRA_QEMU_OPTS)

DTB := $(BUILD_ROOT)/qemu_virt.dtb
DTS := $(BUILD_ROOT)/qemu_virt.dts

# Target compilation and linking go through musl's wrapper.  It supplies
# musl's include tree, crt startup objects and libc.a while retaining the
# compiler's runtime library (libgcc) for arithmetic helpers.
CC := $(MUSL_CC)
CPP := $(CC) -E
AR := $(MUSL_CROSS_COMPILE)ar
RANLIB := $(MUSL_CROSS_COMPILE)ranlib
HOSTCC ?= cc

CFLAGS := -std=gnu11
CFLAGS += -D_GNU_SOURCE
CFLAGS += -Wall -Wextra -Werror
CFLAGS += -march=rv64gc -mabi=lp64d
CFLAGS += -fno-stack-protector
CFLAGS += -fno-pie
CFLAGS += -isystem $(MUSL_INC)
# BRK-specific headers (brk/*, libcmdfw.h, libbrkcc.h) live alongside
# the old libc headers.  Search them only after musl so a standard header
# can never be shadowed by the removed implementation.
CFLAGS += -idirafter ./usr/include
CFLAGS += -idirafter $(BUILD_ROOT)/include
CFLAGS += -MMD -MP

LDFLAGS := -no-pie -z max-page-size=4096 -static
LIBGCC ?= -lgcc
LDLIBS :=

# Build variants, mirroring the kernel's BUILD types: debug keeps
# frame pointers and full DWARF for guest debugging, release optimizes
# for size and drops sections the linker cannot reach.
ifeq ($(BUILD),debug)
CFLAGS += -Og
CFLAGS += -ggdb
CFLAGS += -gdwarf-4
CFLAGS += -fno-omit-frame-pointer
else ifeq ($(BUILD),release)
CFLAGS += -O2
CFLAGS += -DNDEBUG
CFLAGS += -fomit-frame-pointer
CFLAGS += -fno-unwind-tables
CFLAGS += -fno-asynchronous-unwind-tables
CFLAGS += -ffunction-sections
CFLAGS += -fdata-sections
# The kernel links through $(LD) directly and passes --gc-sections bare;
# userland links through the gcc driver, which wants the -Wl, spelling.
LDFLAGS += -Wl,--gc-sections
else
$(error Unknown build type '$(BUILD)')
endif

HOST_CFLAGS ?= -std=gnu11 -O2 -Wall -Wextra -Werror
HOST_CFLAGS += -I$(BUILD_ROOT)/include -idirafter usr/include

USER_LD_SOURCE := user.ld.S
USER_LD := $(USER_BUILD_ROOT)/user.ld

# libcmdfw.a holds the BRK command helpers and links against musl.  The
# C library itself is musl's static archive, supplied by the musl-gcc
# wrapper after this archive on the link line.
LIBCMD_DIR := usr/lib/libcmdfw
LIBCMD_SRCS := $(sort $(shell find $(LIBCMD_DIR) -name '*.c' -print))
LIBCMD_OBJS := $(patsubst %.c,$(OBJDIR)/%.o,$(LIBCMD_SRCS))
LIBCMD_A := $(USER_BUILD_ROOT)/libcmdfw.a
BASE_LIBS := $(LIBCMD_A)
LIBS := $(BASE_LIBS)

# The command tree mirrors the root filesystem: a command under bin/ is
# installed to /bin, one under usr/bin/ to /usr/bin, sbin/ to /sbin.
# A command is either a single source file (bin/foo.c) or a directory of
# sources (bin/foo/**/*.c), which keeps multi-file commands easy to
# navigate.  The binary name is the basename, so command names must be
# unique across the three roots.  The shell, the on-target compiler suite,
# the test harness and init are ordinary directory commands under
# usr/bin/brk-sh, usr/bin/brk-cc, usr/bin/brk-test and sbin/init.
CMD_DIRS := bin usr/bin sbin
USER_SINGLE_SRCS := $(sort $(foreach d,$(CMD_DIRS),$(wildcard $(d)/*.c)))
USER_SINGLE_PROGS := $(basename $(notdir $(USER_SINGLE_SRCS)))
USER_DIRS := $(sort $(foreach d,$(CMD_DIRS),\
	$(patsubst %/,%,$(wildcard $(d)/*/))))
# brk-test still exercises the removed BRK-private ABI.  Keep it out of
# the default image until its suites are ported to Linux syscalls.
USER_DIRS := $(filter-out usr/bin/brk-test,$(USER_DIRS))
USER_DIR_PROGS := $(notdir $(USER_DIRS))
USER_DIR_SRCS := $(sort $(foreach d,$(USER_DIRS),\
	$(shell find $(d) -name '*.c' -print)))

# /bin is reserved for simple single-file commands.  Multi-file programs
# live under usr/bin/ (or sbin/ for system commands).
ifneq ($(wildcard bin/*/),)
$(error bin/ may only contain single-file commands; move directories to usr/bin)
endif

# The compiler suite shares one internal library between the brk-cc driver
# and the four stage executables (brk-cpp, brk-cc1, brk-as, brk-ld).  The
# core is build-only; the public header is installed from usr/include.
CC_CORE_DIR := usr/lib/libbrkcc
CC_CORE_SRCS := $(sort $(wildcard $(CC_CORE_DIR)/*.c))
CC_CORE_OBJS := $(patsubst %.c,$(OBJDIR)/%.o,$(CC_CORE_SRCS))
CC_CORE_A := $(USER_BUILD_ROOT)/libbrkcc.a
CC_PROGS := brk-cc brk-cpp brk-cc1 brk-as brk-ld
CC_PROG_BINS := $(addprefix $(BINDIR)/,$(CC_PROGS))
# Per-program flag escape hatch: CFLAGS_<prog> is appended when compiling
# any object of that program and when linking it, so a single program can
# opt out of a global flag without weakening the rest of the tree.

# Vendored third-party sources live under vendor/ as byte-for-byte
# copies of the upstream release trees and compile with warnings visible
# but without -Werror, mirroring the kernel's vendor/ policy.  The Lua
# tree keeps the upstream layout (sources under src/) including files
# the build never touches: luac.c, the standalone bytecode-compiler
# frontend with its own main(), and the upstream Makefiles.
LUA_DIR := vendor/lua-5.5.1/src
CFLAGS_lua := -Wno-error
# musl annotates snprintf and the status-line formatting intentionally
# truncates long debug strings; keep that warning out of the error gate.
CFLAGS_edit := -Wno-error=format-truncation
CFLAGS_ved := -Wno-error=format-truncation
LUA_SRCS := $(sort $(filter-out $(LUA_DIR)/luac.c,\
	$(wildcard $(LUA_DIR)/*.c)))
LUA_OBJS := $(patsubst $(LUA_DIR)/%.c,$(OBJDIR)/$(LUA_DIR)/%.o,$(LUA_SRCS))

# Rebuild everything when the compiler or flags change.  The stamp rule
# below runs on every build but only rewrites the file when this signature
# changed; every object depends on the stamp, so a changed signature
# outdates the whole tree at once.  Extend the signature when adding a
# new CFLAGS_<prog> or another build input.
FLAGS_STAMP := $(USER_BUILD_ROOT)/.build-flags
FLAGS_DEP := $(FLAGS_STAMP)
FLAGS_SIGNATURE := BUILD=$(BUILD) CC=$(CC) AR=$(AR) RANLIB=$(RANLIB) \
	CFLAGS=$(CFLAGS) LDFLAGS=$(LDFLAGS) LDLIBS=$(LDLIBS) \
	MUSL=$(MUSL_DIR) HOSTCC=$(HOSTCC) HOST_CFLAGS=$(HOST_CFLAGS) \
	CFLAGS_lua=$(CFLAGS_lua) CFLAGS_edit=$(CFLAGS_edit) \
	CFLAGS_ved=$(CFLAGS_ved)

USER_PROGS := $(sort $(USER_SINGLE_PROGS) $(USER_DIR_PROGS)) lua
USER_BINS := $(addprefix $(BINDIR)/,$(USER_PROGS))
USER_OBJS := $(patsubst %.c,$(OBJDIR)/%.o,\
	$(USER_SINGLE_SRCS) $(USER_DIR_SRCS))
DEPS := $(LIBCMD_OBJS:.o=.d) $(USER_OBJS:.o=.d) \
	$(CC_CORE_OBJS:.o=.d) $(LUA_OBJS:.o=.d)

# libc tests are normal library-linked programs under tests/libc.
TEST_SRCS := $(sort $(wildcard tests/libc/*.c))
TEST_OBJS := $(patsubst tests/%.c,$(OBJDIR)/tests/%.o,$(TEST_SRCS))
TEST_BINS := $(patsubst tests/%.c,$(USER_BUILD_ROOT)/tests/%,$(TEST_SRCS))
ABI_GCC_OBJ := $(USER_BUILD_ROOT)/tests/abi_gcc.o
DEPS += $(TEST_OBJS:.o=.d) $(ABI_GCC_OBJ:.o=.d)

CC_HOST := $(BUILD_ROOT)/cc-host
CC_HOST_OBJDIR := $(BUILD_ROOT)/cc-host-obj
CC_HOST_CORE_OBJS := $(patsubst %.c,$(CC_HOST_OBJDIR)/%.o,$(CC_CORE_SRCS))
CC_HOST_CORE_A := $(CC_HOST_OBJDIR)/libbrkcc.a
CC_HOST_TOOL_DIR := $(BUILD_ROOT)/cc-host-tools
CC_HOST_TOOLS := $(addprefix $(CC_HOST_TOOL_DIR)/,brk-cpp brk-cc1 brk-as brk-ld)
CC_HOST_MAIN_OBJS := $(patsubst %.c,$(CC_HOST_OBJDIR)/%.o,\
	$(foreach p,$(CC_PROGS),usr/bin/$(p)/main.c))
DEPS += $(CC_HOST_CORE_OBJS:.o=.d) $(CC_HOST_MAIN_OBJS:.o=.d)

.PHONY: all lib cc-host tests check check-in-system host-tests clean \
	cc-tests cc-link-tests help hooks list-progs kernel rootfs run debug \
	gdb-server gdb-client dtb dts musl FORCE

all: $(USER_BINS)

lib: $(MUSL_STAMP) $(LIBCMD_A)

musl: $(MUSL_STAMP)

# Build musl in a disposable copy of $(MUSL_SRC), then install a static
# sysroot under $(MUSL_DIR).  The wrapper installed as musl-gcc carries
# the include and library paths, so no external sysroot installation is
# needed.
$(MUSL_STAMP): scripts/build-musl.sh FORCE
	$(Q)mkdir -p $(BUILD_ROOT)
	$(Q)if [ -f $@ ] && [ "$(MUSL_SRC)" -ot "$@" ] && \
		[ scripts/build-musl.sh -ot "$@" ]; then \
		:; \
	else \
		scripts/build-musl.sh "$(MUSL_SRC)" "$(MUSL_SRC_COPY)" \
			"$(MUSL_DIR)" "$(MUSL_CROSS_COMPILE)"; \
	fi

cc-host: $(CC_HOST)

tests: $(TEST_BINS) $(ABI_GCC_OBJ)

# GCC-built half of the cross-compiler ABI test (tests/cc/abi_cross.c is
# compiled on target by cc).
$(ABI_GCC_OBJ): tests/cc/abi_gcc.c $(FLAGS_DEP)
	$(Q)mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c -o $@ $<

# One entry point for validation.  check covers everything that runs
# without a kernel boot: the libc tests are built (they execute inside
# BRK) and the float engines are compared against glibc on the host.
check: tests host-tests cc-link-tests

# Boots BRK in QEMU through scripts/run-brk-test.sh, runs the brk-test
# suites inside the guest and reports pass/fail.  Rebuilds the kernel
# and rootfs as needed.
check-in-system:
	$(Q)KERNEL_ROOT="$(abspath $(KERNEL_ROOT))" \
		CROSS_COMPILE="$(CROSS_COMPILE)" scripts/run-brk-test.sh all

# Boots BRK and compiles/runs the tests/cc sources with the on-target cc.
cc-tests:
	$(Q)KERNEL_ROOT="$(abspath $(KERNEL_ROOT))" \
		CROSS_COMPILE="$(CROSS_COMPILE)" scripts/run-cc-tests.sh

# Host-side object/archive/linker tests; runs the RISC-V ELF writer but
# does not execute the resulting programs.
cc-link-tests: $(CC_HOST)
	$(Q)tests/cc/link_tests.sh

# Host-side validation of the libc floating-point stack: the engines
# are pure arithmetic, so host results transfer to the riscv64 build.
host-tests: $(UAPI_STAMP)
	$(Q)BUILD_ROOT="$(abspath $(BUILD_ROOT))" HOSTCC="$(HOSTCC)" \
		tests/host/run.sh

list-progs:
	@printf '%s\n' $(USER_PROGS)

kernel:
	$(Q)$(MAKE) -C $(KERNEL_ROOT) ARCH=$(KERNEL_ARCH) BUILD=$(KERNEL_BUILD) \
		CROSS_COMPILE=$(CROSS_COMPILE) $(KERNEL_MAKE_ARGS)

# Dynamic-linking artifacts: built with the Linux-hosted cross
# toolchain (the Newlib one cannot emit shared objects).  ld-brk.so
# is a static PIE whose only runtime relocations are R_RISCV_RELATIVE
# (hidden visibility + -Bsymbolic), so the kernel's base-relocation
# pass fully self-relocates it - no bootstrap goblin needed.
LINUX_CROSS ?= riscv64-linux-gnu-
DYN_CC := $(LINUX_CROSS)gcc
DYN_CFLAGS := -march=rv64gc -mcmodel=medany -ffreestanding -fno-builtin \
	-fno-stack-protector -nostdlib -Wall -Wextra -Werror \
	-I$(BUILD_ROOT)/include -I./usr/include
DYN_OUT := $(BUILD_ROOT)/$(BUILD)
LIBC_SO := $(DYN_OUT)/libc.so
DYN_ARTIFACTS := $(DYN_OUT)/ld-brk.so $(DYN_OUT)/libhello.so \
	$(DYN_OUT)/tests/libc/dynhello $(DYN_OUT)/libplug.so \
	$(DYN_OUT)/tests/libc/dynopen $(LIBC_SO) \
	$(DYN_OUT)/libdyn.so $(DYN_OUT)/tests/libc/dynprog \
	$(DYN_OUT)/tests/libc/dyninter

$(DYN_OUT)/ld-brk.so: dyn/ldso/ld.c $(UAPI_STAMP)
	$(Q)$(DYN_CC) $(DYN_CFLAGS) -fPIC -fvisibility=hidden \
		-Wl,-Bsymbolic -Wl,--hash-style=sysv -Wl,-E \
		-static-pie dyn/ldso/ld.c -o $@

$(DYN_OUT)/libhello.so: dyn/test/libhello.c
	$(Q)$(DYN_CC) $(DYN_CFLAGS) -shared -fPIC -Wl,--hash-style=sysv \
		-Wl,-soname,libhello.so dyn/test/libhello.c -o $@

$(DYN_OUT)/libplug.so: dyn/test/libplug.c
	$(Q)$(DYN_CC) $(DYN_CFLAGS) -shared -fPIC -Wl,--hash-style=sysv \
		-Wl,-soname,libplug.so dyn/test/libplug.c -o $@

$(DYN_OUT)/tests/libc/dynopen: dyn/test/dynopen.c
	$(Q)mkdir -p $(DYN_OUT)/tests/libc
	$(Q)$(DYN_CC) $(DYN_CFLAGS) -fPIE dyn/test/dynopen.c \
		-Wl,-e,_start -pie -Wl,--hash-style=sysv -Wl,--export-dynamic \
		-Wl,-dynamic-linker,/lib/ld-brk.so -o $@

# Shared libc: the same sources as libc.a, rebuilt PIC with the
# Linux-hosted toolchain (the Newlib linker cannot emit shared
# objects) and linked with -lgcc so soft-float helpers such as
# __trunctfdf2 - which the archive pulls lazily for static binaries -
# are baked into the image.  _start stays out: every dynamically
# linked executable carries its own crt0.
LIBC_PIC_DIR := $(DYN_OUT)/obj/libc
LIBC_SO_CFLAGS := -std=gnu11 -Wall -Wextra -Werror -march=rv64gc \
	-mcmodel=medany -ffreestanding -nostdinc -fno-stack-protector \
	-fPIC -I./usr/include -I$(BUILD_ROOT)/include
LIBC_SO_SRCS := $(filter-out %/stdlib/_start.c,$(LIBC_SRCS))
LIBC_SO_OBJS := $(patsubst $(LIBC_DIR)/%.c,$(LIBC_PIC_DIR)/%.o, \
	$(LIBC_SO_SRCS))

$(LIBC_PIC_DIR)/%.o: $(LIBC_DIR)/%.c $(UAPI_STAMP)
	$(Q)mkdir -p $(dir $@)
	$(Q)$(DYN_CC) $(LIBC_SO_CFLAGS) -c -o $@ $<

$(LIBC_SO): $(LIBC_SO_OBJS)
	$(Q)$(DYN_CC) -shared -march=rv64gc -mcmodel=medany -nostdlib \
		-Wl,-soname,libc.so -Wl,--hash-style=sysv \
		-o $@ $(LIBC_SO_OBJS) -lgcc

$(DYN_OUT)/libdyn.so: dyn/test/libdyn.c
	$(Q)$(DYN_CC) $(DYN_CFLAGS) -shared -fPIC -Wl,--hash-style=sysv \
		-Wl,-soname,libdyn.so dyn/test/libdyn.c -o $@

$(DYN_OUT)/tests/libc/dynprog: dyn/crt/crt0_dyn.c dyn/test/dynprog.c $(LIBC_SO)
	$(Q)mkdir -p $(DYN_OUT)/tests/libc
	$(Q)$(DYN_CC) $(DYN_CFLAGS) -fPIE dyn/crt/crt0_dyn.c \
		dyn/test/dynprog.c -L$(DYN_OUT) -lc \
		-Wl,-e,_start -pie -Wl,--hash-style=sysv \
		-Wl,-dynamic-linker,/lib/ld-brk.so -o $@

$(DYN_OUT)/tests/libc/dyninter: dyn/crt/crt0_dyn.c dyn/test/dyninter.c \
		$(DYN_OUT)/libdyn.so $(LIBC_SO)
	$(Q)mkdir -p $(DYN_OUT)/tests/libc
	$(Q)$(DYN_CC) $(DYN_CFLAGS) -fPIE dyn/crt/crt0_dyn.c \
		dyn/test/dyninter.c -Wl,--no-as-needed $(DYN_OUT)/libdyn.so \
		-L$(DYN_OUT) -lc \
		-Wl,-e,_start -pie -Wl,--hash-style=sysv -Wl,--export-dynamic \
		-Wl,-dynamic-linker,/lib/ld-brk.so -o $@

$(DYN_OUT)/tests/libc/dynhello: dyn/test/dynhello.c $(DYN_OUT)/libhello.so
	$(Q)mkdir -p $(DYN_OUT)/tests/libc
	$(Q)$(DYN_CC) $(DYN_CFLAGS) -fPIE dyn/test/dynhello.c \
		-Wl,--no-as-needed $(DYN_OUT)/libhello.so \
		-Wl,-e,_start -pie -Wl,--hash-style=sysv \
		-Wl,-dynamic-linker,/lib/ld-brk.so -o $@

dyn: $(DYN_ARTIFACTS)

rootfs: $(ROOTFS_IMG)

$(ROOTFS_IMG): $(ROOTFS_DEPS) $(MUSL_STAMP)
	$(Q)KERNEL_ROOT="$(abspath $(KERNEL_ROOT))" \
		BUILD_ROOT="$(abspath $(BUILD_ROOT))" \
		BUILD="$(BUILD)" \
		CROSS_COMPILE="$(CROSS_COMPILE)" \
		MUSL_CROSS_COMPILE="$(MUSL_CROSS_COMPILE)" \
		$(MKROOTFS) "$@"

run: $(ROOTFS_IMG) kernel
	$(Q)$(QEMU) $(QEMU_OPTS) -kernel $(KERNEL_ELF)

debug: $(ROOTFS_IMG) kernel
	$(Q)$(QEMU) $(QEMU_OPTS) -kernel $(KERNEL_ELF) -d int

gdb-server: $(ROOTFS_IMG) kernel
	$(Q)$(QEMU) $(QEMU_OPTS) -S -s -kernel $(KERNEL_ELF)

gdb-client: kernel
	$(Q)$(GDB) --tui -quiet -ex "target remote :1234" $(KERNEL_ELF)

dtb: $(DTB)

$(DTB):
	$(Q)mkdir -p $(dir $@)
	$(Q)$(QEMU) -M virt,dumpdtb=$@

dts: $(DTS)

$(DTS): $(DTB)
	$(Q)command -v dtc >/dev/null 2>&1 || \
		{ echo "error: dtc not found in PATH" >&2; exit 1; }
	$(Q)dtc -I dtb -O dts $< -o $@

hooks:
	@git config core.hooksPath .githooks
	@echo "  HOOK    core.hooksPath=.githooks"

check-header-guard:
	@./scripts/fix_header_guard.py bin dyn sbin tests usr

fix-header-guard:
	@./scripts/fix_header_guard.py --fix bin dyn sbin tests usr

help:
	@echo "Targets:"
	@echo "  all                Build all user programs (default)"
	@echo "  lib                Build libc.a and libcmdfw.a"
	@echo "  cc-host            Build the host-side brk-cc driver and stage tools"
	@echo "  tests              Build libc tests under tests/libc"
	@echo "  check              Build libc tests and run the host float validation"
	@echo "  check-in-system    Boot BRK in QEMU and run the brk-test suites"
	@echo "  cc-tests           Compile and run tests/cc with the on-target brk-cc"
	@echo "  cc-link-tests      Host-side object/archive/linker tests"
	@echo "  host-tests         Run the host float validation under tests/host"
	@echo "  list-progs         Print the names of all user programs"
	@echo "  kernel             Build the kernel (KERNEL_BUILD=debug|release)"
	@echo "  rootfs             Build the root filesystem image"
	@echo "  run                Build kernel + rootfs and boot in QEMU"
	@echo "  debug              Boot with QEMU interrupt tracing"
	@echo "  gdb-server         Start QEMU with a GDB stub"
	@echo "  gdb-client         Connect GDB to localhost:1234"
	@echo "  dtb / dts          Dump the QEMU virt device tree"
	@echo "  hooks              Enable the Conventional Commit hook"
	@echo "  clean              Remove $(BUILD_ROOT)"
	@echo "  fix-header-guard   Fix the header guard macros"
	@echo "  check-header-guard Check if the header guards follow the standards"
	@echo "  help               Show this help"
	@echo ""
	@echo "Layout (mirrors the rootfs install paths):"
	@echo "  bin/                single-file commands installed under /bin"
	@echo "  sbin/               commands installed under /sbin (init/)"
	@echo "  usr/bin/            complex commands installed under /usr/bin"
	@echo "                      (brk-cc, brk-sh, brk-test, ...)"
	@echo "  usr/include/        public headers"
	@echo "  usr/lib/libc/       BRK C library"
	@echo "  usr/lib/libcmdfw/   BRK command helpers"
	@echo "  usr/lib/libbrkcc/   compiler core library sources"
	@echo "  vendor/lua-5.5.1/   vendored Lua 5.5.1 (installed as lua)"
	@echo ""
	@echo "Configurable variables:"
	@echo "  CROSS_COMPILE=<prefix>"
	@echo "  BUILD_ROOT=<path>        default: build"
	@echo "  BUILD=<type>             default: debug (debug|release)"
	@echo "  KERNEL_ROOT=<path>       default: ../brk"
	@echo "  KERNEL_ARCH=<arch>       default: riscv"
	@echo "  KERNEL_BUILD=<type>      default: debug (debug|release)"
	@echo "  KERNEL_BUILD_ROOT=<path> default: KERNEL_ROOT/build/ARCH/BUILD"
	@echo "  KERNEL_MAKE_ARGS=...     extra arguments passed to the kernel make"
	@echo "  ROOTFS_IMG=<path>        default: BUILD_ROOT/BUILD/rootfs.img"
	@echo "  M=<size>                 default: 128M"
	@echo "  SMP=<n>                  default: 3"
	@echo "  QEMU=<path>              default: qemu-system-riscv64"
	@echo "  GDB=<path>"
	@echo "  HOSTCC=<cc>              default: cc"

$(BUILD_ROOT):
	mkdir -p $@

$(BINDIR): | $(BUILD_ROOT)
	mkdir -p $@

# Copy only the kernel UAPI headers into a private include root: the
# kernel's implementation headers (everything outside include/uapi) are
# never exposed to userland builds.
$(UAPI_STAMP): Makefile $(UAPI_SRC) $(UAPI_HEADERS) $(UAPI_ARCH_HEADERS) | $(BUILD_ROOT)
	$(RM) -rf $(UAPI_DIR)
	mkdir -p $(UAPI_DIR)
	cp -a "$(UAPI_SRC)/." "$(UAPI_DIR)/"
	@if [ -d "$(UAPI_ARCH_SRC)" ]; then \
		cp -a "$(UAPI_ARCH_SRC)/." "$(UAPI_DIR)/"; \
	fi
	touch $@

$(USER_LD): $(USER_LD_SOURCE) $(FLAGS_DEP) | $(BUILD_ROOT)
	@mkdir -p $(dir $@)
	$(CPP) $(CFLAGS) -P -o $@ $<

$(OBJDIR)/%.o: %.c $(FLAGS_DEP) $(MUSL_STAMP) | $(UAPI_STAMP)
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c -o $@ $<

$(OBJDIR)/tests/%.o: tests/%.c $(FLAGS_DEP) $(MUSL_STAMP) | $(UAPI_STAMP)
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c -o $@ $<

# The host cc helper builds with the host toolchain but shares the build
# flag signature, so host flag changes rebuild it as well.
$(CC_HOST_OBJDIR)/%.o: %.c $(UAPI_STAMP) $(FLAGS_DEP)
	@mkdir -p $(dir $@)
	$(HOSTCC) $(HOST_CFLAGS) -MMD -MP -c -o $@ $<

$(LIBC_A): $(LIBC_OBJS)
	$(RM) $@
	$(AR) rcs $@ $^
	$(RANLIB) $@

$(LIBCMD_A): $(LIBCMD_OBJS)
	$(RM) $@
	$(AR) rcs $@ $^
	$(RANLIB) $@

$(CC_CORE_A): $(CC_CORE_OBJS)
	$(RM) $@
	$(AR) rcs $@ $^
	$(RANLIB) $@

# The compiler commands link the shared core archive before the C library.
$(CC_PROG_BINS): LIBS := $(CC_CORE_A) $(BASE_LIBS)
$(CC_PROG_BINS): $(CC_CORE_A)

# $(1) command name, $(2) source root (bin, usr/bin, sbin).  The
# target-specific CFLAGS append is the per-program escape hatch: setting
# CFLAGS_<name> in this file adds flags to every object of that program
# and to its link, leaving every other program untouched.
define ADD_SINGLE_PROGRAM
$(OBJDIR)/$(2)/$(1).o: CFLAGS += $$(CFLAGS_$(1))
$(BINDIR)/$(1): $(OBJDIR)/$(2)/$(1).o $(LIBS) $(MUSL_STAMP) | $(BINDIR)
	$(CC) $(CFLAGS) $$(CFLAGS_$(1)) $(LDFLAGS) -o $$@ $$< $$(LIBS) $(LDLIBS)
endef

# $(1) command name, $(2) source root.  The pattern-specific CFLAGS
# append covers every object of the directory command, however deep its
# sources nest.
define ADD_DIR_PROGRAM
$(OBJDIR)/$(2)/$(1)/%.o: CFLAGS += $$(CFLAGS_$(1))
$(BINDIR)/$(1): $(patsubst %.c,$(OBJDIR)/%.o,$(filter $(2)/$(1)/%,$(USER_DIR_SRCS))) $(LIBS) $(MUSL_STAMP) | $(BINDIR)
	$(CC) $(CFLAGS) $$(CFLAGS_$(1)) $(LDFLAGS) -o $$@ $$(filter $(OBJDIR)/%.o,$$^) $$(LIBS) $(LDLIBS)
endef

$(foreach d,$(CMD_DIRS),\
	$(foreach p,$(basename $(notdir $(wildcard $(d)/*.c))),\
		$(eval $(call ADD_SINGLE_PROGRAM,$(p),$(d)))))
$(foreach d,$(USER_DIRS),\
	$(eval $(call ADD_DIR_PROGRAM,$(notdir $(d)),$(patsubst %/,%,$(dir $(d))))))

# Vendored Lua interpreter: linked from vendor/lua-5.5.1 (see the Lua
# section of the top-level README for provenance and build policy).
$(OBJDIR)/$(LUA_DIR)/%.o: $(LUA_DIR)/%.c $(FLAGS_DEP) | $(UAPI_STAMP)
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(CFLAGS_lua) -c -o $@ $<

$(BINDIR)/lua: $(LUA_OBJS) $(LIBS) $(MUSL_STAMP) | $(BINDIR)
	$(CC) $(CFLAGS) $(CFLAGS_lua) $(LDFLAGS) -o $@ $(LUA_OBJS) \
		$(LIBS) $(LDLIBS)

$(USER_BUILD_ROOT)/tests/%: $(OBJDIR)/tests/%.o $(LIBS) $(MUSL_STAMP)
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ $< $(LIBS) $(LDLIBS)

$(CC_HOST_CORE_A): $(CC_HOST_CORE_OBJS)
	$(RM) $@
	$(AR) rcs $@ $^
	$(RANLIB) $@

$(CC_HOST_TOOL_DIR)/%: $(CC_HOST_OBJDIR)/usr/bin/%/main.o $(CC_HOST_CORE_A)
	@mkdir -p $(dir $@)
	$(HOSTCC) $(HOST_CFLAGS) -o $@ $< $(CC_HOST_CORE_A)

$(CC_HOST): $(CC_HOST_OBJDIR)/usr/bin/brk-cc/main.o $(CC_HOST_CORE_A)
	$(HOSTCC) $(HOST_CFLAGS) -o $@ $< $(CC_HOST_CORE_A)

$(CC_HOST): $(CC_HOST_TOOLS)

clean:
	$(RM) -rf $(BUILD_ROOT)

# Runs on every build but only rewrites the stamp file when the signature
# changed (see FLAGS_SIGNATURE above); the rewrite outdates every object at
# once, so stale objects never mix with new flags.
$(FLAGS_STAMP): FORCE
	$(Q)mkdir -p $(dir $@)
	$(Q)printf '%s\n' '$(FLAGS_SIGNATURE)' > $@.tmp
	$(Q)if cmp -s $@.tmp $@; then \
		rm -f $@.tmp; \
	else \
		mv -f $@.tmp $@; \
		echo "  SYNC    $@ (build flags changed)"; \
	fi

-include $(DEPS)
