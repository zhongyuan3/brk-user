# BRK Userland

BRK userland provides the user-space programs, C library, command helpers and
tests used by the [BRK kernel](https://github.com/zhongyuan3/brk).  The kernel
source tree is expected at `../brk` by default, but its location is
configurable with `KERNEL_ROOT`.

## Layout

```text
bin/                    # single-file commands installed under /bin (*.c)
sbin/                   # commands installed under /sbin (init/)
usr/
├── bin/                # complex commands installed under /usr/bin
├── include/            # public headers (libcmdfw.h, libbrkcc.h, POSIX headers)
└── lib/
    ├── libc/           # BRK C library (libc API; math/ written from scratch)
    ├── libcmdfw/       # command helper library (cmdfw_* API)
    └── libbrkcc/       # compiler core (build-only libbrkcc.a)
vendor/
└── lua-5.5.1/          # upstream Lua 5.5.1 tree, copied verbatim (installed as lua)
tests/                  # host float validation + cc/libc/lua suites
etc/                    # copied into the rootfs as /etc
scripts/                # rootfs packaging and host-side utilities
user.ld.S               # user program linker script
```

The command tree mirrors the root filesystem: a command under `bin/` is
installed to `/bin`, one under `usr/bin/` to `/usr/bin`, `sbin/` to
`/sbin`.  There is no packaging whitelist—the location *is* the rule.
`bin/` is reserved for simple single-file commands; complex multi-file
programs live under `usr/bin/`.  The rootfs also creates compatibility
links such as `/bin/cc -> /usr/bin/brk-cc` and `/bin/sh -> /usr/bin/brk-sh`.
`vendor/`, `tests/` and `scripts/` are host-side assets organized by
role instead of install location.

The `libc` and `libcmdfw` sources are archived into separate `libc.a` and
`libcmdfw.a` archives; every user program links both.  `make lib` builds
them.  A future on-target toolchain would install `usr/include` and
the archives under `/usr` the same way.

A command is either a single source file (`bin/foo.c`) or a directory
of sources (`bin/foo/**/*.c`).  The build system links all sources in a
command directory into a single executable named after that directory.

## Editors

`/usr/bin/edit` is the small, dependency-free editor: cursor movement,
insertion, deletion, save and quit, without syntax highlighting.

`/usr/bin/ved` is the richer visual editor.  It adds syntax highlighting
(C/C++/assembly, shell, and Lua), line numbers, find/replace, undo/redo,
marks with copy/cut/paste, go-to-line, and a help screen.  Press `F1` inside `ved` for the key list.

## Requirements

- A RISC-V 64 cross toolchain, for example `riscv64-unknown-elf-`
- QEMU system mode for running BRK
- The BRK kernel source tree, by default at `../brk`
- `brk-tools` for rootfs image creation, by default at `../brk-tools`
- A host C compiler for `cc-host`
- GDB for the GDB targets
- `dtc` for the device-tree source target

## Build

```sh
# Build all user commands
make

# Build libc.a and libcmdfw.a only
make lib

# Build the host-side version of cc
make cc-host

# Build the libc tests under tests/libc
make tests

# Boot BRK and exercise the tests/cc sources with the on-target cc
make cc-tests

# Host-side CCO2/object/linker checks (does not boot BRK)
make cc-link-tests

# List all discovered commands
make list-progs

# Build the kernel (debug by default)
make kernel CROSS_COMPILE=riscv64-unknown-elf-

# Show targets and configurable variables
make help
```

Useful variables:

| Variable              | Description                                      |
| --------------------- | ------------------------------------------------ |
| `CROSS_COMPILE`       | Cross-toolchain prefix                           |
| `BUILD_ROOT`          | Userland/rootfs build directory, default `build` |
| `BUILD`               | Userland build type, `debug` (default) or `release` |
| `KERNEL_ROOT`         | Kernel tree, default `../brk`                    |
| `KERNEL_ARCH`         | Kernel architecture, default `riscv`             |
| `KERNEL_BUILD`        | Kernel build type, default `debug`               |
| `KERNEL_BUILD_ROOT`   | Kernel build directory, derived from the above   |
| `KERNEL_MAKE_ARGS`    | Extra arguments passed to the kernel make        |
| `ROOTFS_IMG`          | Rootfs image path, default `build/<BUILD>/rootfs.img` |
| `M` / `SMP`           | QEMU RAM size / CPU count, defaults `128M` / `3` |
| `QEMU` / `GDB`        | Tool paths used by the boot/debug targets        |
| `EXTRA_QEMU_OPTS`     | Extra QEMU arguments                             |
| `HOSTCC`              | Host C compiler for `cc-host`                    |
| `LIBGCC`              | Optional libgcc fallback                         |

Mirroring the kernel's `BUILD` knob, userland objects, programs,
archives and the rootfs image all live under `build/<BUILD>/`, so the
`debug` and `release` trees never overwrite each other.  `debug` builds
with `-Og -ggdb` and frame pointers for guest debugging; `release`
builds with `-O2`, `-DNDEBUG` and `--gc-sections` for size.  Objects
also depend on a build-flag signature stamp
(`build/<BUILD>/.build-flags`): changing the compiler or any flag entry
in the Makefile rebuilds the whole variant instead of silently mixing
old and new objects.

One escape hatch exists for per-program flags: setting `CFLAGS_<prog>`
in the Makefile appends to every compile and the final link of that
program only, which is how vendored Lua opts out of `-Werror`
(`CFLAGS_lua := -Wno-error`) without weakening any other command.

The build copies the kernel UAPI headers from
`$(KERNEL_ROOT)/include/uapi` into the private build include directory.
Kernel implementation headers are not exposed to userland.

## Rootfs and QEMU

The rootfs, QEMU boot and GDB workflows live in this repository:

```sh
# Build or force-regenerate the rootfs image
make rootfs CROSS_COMPILE=riscv64-unknown-elf-

# Build kernel + rootfs and boot in QEMU
make run CROSS_COMPILE=riscv64-unknown-elf-

# Additional boot/debug helpers
make debug CROSS_COMPILE=riscv64-unknown-elf-
make gdb-server CROSS_COMPILE=riscv64-unknown-elf-
make gdb-client CROSS_COMPILE=riscv64-unknown-elf-
make dtb
make dts
```

`run`, `debug` and `gdb-server` build the kernel through `KERNEL_ROOT` before
starting QEMU. Use `KERNEL_BUILD=release` to boot a release kernel, and
`BUILD=release` to boot release userland as well. The rootfs image is
written to `build/<BUILD>/rootfs.img` by default.

The rootfs script builds the user commands and libc tests, then installs:

- commands at their mirrored paths: `bin/` under `/bin`, `sbin/` under
  `/sbin`, `usr/bin/` under `/usr/bin`
- compatibility symlinks `/bin/cc`, `/bin/cpp`, `/bin/cc1`, `/bin/as`,
  `/bin/ld`, `/bin/sh`, and `test` as `/bin/[`
- vendored `lua` under `/usr/bin/lua`
- `/etc` configuration files
- `tests/` under `/home/tests`
- libc test binaries under `/home/tests/libc`
- the full `usr/include` tree, including POSIX headers, under `/usr/include`

`KERNEL_ROOT` and `TOOLS_ROOT` can be overridden when the kernel or
`brk-tools` repositories are checked out elsewhere.

### Accounts and password hashes

`etc/passwd`, `etc/group` and `etc/shadow` seed the rootfs `/etc`.  The
`shadow` hashes use the BRK `$sha256$` scheme, `hex(SHA256(salt + password))`;
`scripts/pwutil.py` generates, verifies and updates them:

```sh
scripts/pwutil.py list etc/shadow
scripts/pwutil.py passwd user   # prompts, then updates etc/shadow
```

Since `etc/shadow` is committed with seeded hashes for the preconfigured
accounts, treat them as public test credentials, not secrets.

## Tests

The suites live in different places because they run differently:

| Suite                           | Sources       | Runs        | Entry point |
| ------------------------------- | ------------- | ----------- | ----------- |
| libc/system functional + stress | `usr/bin/brk-test/` | inside BRK | `/usr/bin/brk-test all` |
| libc unit tests                 | `tests/libc`  | inside BRK  | `/home/tests/libc/alloc` |
| cc tests                        | `tests/cc`    | inside BRK  | compile with the on-target cc |
| cc object/linker tests          | `tests/cc`    | on the host | `make cc-link-tests` |
| Lua smoke test                  | `tests/lua`   | inside BRK  | `lua /home/tests/lua/smoke.lua` |
| float engine validation         | `tests/host`  | on the host | `make host-tests` |

Two targets wrap these entry points: `make check` builds the libc tests,
runs the host float validation and the host cc linker tests without booting
anything, and `make check-in-system` boots BRK in QEMU and runs the brk-test
suites end to end (it rebuilds the kernel and rootfs as needed).

### brk-test

The libc and system test harness is installed under `/usr/bin` and runs
TAP-style suites inside BRK:

```sh
/usr/bin/brk-test functional
/usr/bin/brk-test all
```

See [`usr/bin/brk-test/README.md`](usr/bin/brk-test/README.md) for suite names,
options and stress-test usage.  `scripts/run-brk-test.sh` boots BRK in QEMU,
runs a target inside the guest and reports whether it passed:

```sh
scripts/run-brk-test.sh all
```

### cc tests

The `cc` tests are ordinary source files copied into the rootfs.  Compile and
run them inside BRK with the on-target compiler:

```sh
cc /home/tests/cc/hello.c -o /tmp/hello
/tmp/hello

cc /home/tests/cc/multi_a.c /home/tests/cc/multi_b.c -o /tmp/multi
/tmp/multi
```

`make cc-tests` boots BRK in QEMU and runs the same sources automatically;
`make cc-link-tests` checks the host-side object and linker paths without a
guest boot.

See [`tests/cc/README.md`](tests/cc/README.md) for the full list and expected
outputs.  The compiler is split into the `brk-cpp`, `brk-cc1`, `brk-as` and
`brk-ld` stage executables with `brk-cc` as the driver; `/bin/cc` and the
other conventional names are symlinks.  The public compiler-core header
uses the `brkcc_`/`BRKCC_` namespace.  The implementation is documented in
[`usr/bin/brk-cc/README.md`](usr/bin/brk-cc/README.md).

### libc tests

Libc tests are ordinary programs linked against `libc.a` and installed as
executables:

```sh
/home/tests/libc/alloc
```

The allocator test covers small and large allocations, `calloc`, `realloc`,
coalescing, invalid sizes and concurrent allocation.  See
[`tests/libc/README.md`](tests/libc/README.md) for details.

### Lua

`vendor/lua-5.5.1` is a verbatim copy of the upstream Lua 5.5.1 release
tree (https://www.lua.org, MIT license, as carried by the file headers),
so it can be diffed against the tarball at any time; the sources live
under `src/`.  The build compiles every `src/*.c` except `luac.c`, the
standalone bytecode-compiler frontend with its own `main()`, links the
interpreter statically against `libc.a` and `libcmdfw.a` and installs it
as `/usr/bin/lua`.  It exercises the whole floating-point stack: the
BRK libm, correctly rounded `strtod` and printf
conversions, `setjmp`-based error handling and the kernel's FP context
switching.  The in-system smoke test:

```sh
lua /home/tests/lua/smoke.lua
```

### Host float validation

The math, strtod and printf-float engines are pure arithmetic with no OS
dependencies, so their host behavior transfers to the riscv64 build
unchanged.  `tests/host/run.sh` compiles them straight from the libc
sources and compares against glibc: math within 2 ULP, strtod for value,
endptr and errno agreement, printf byte-for-byte with `%a` checked by
round-trip.  No kernel boot is needed:

```sh
make host-tests
```

## License

This project is licensed under the MIT License.  See [LICENSE](LICENSE) for
details.
