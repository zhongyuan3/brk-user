# brk-cc — A Lightweight User-Space C Compiler for BRK

The compiler is split into four independent executables, following the
classic GCC pipeline:

| Component | Input | Output |
| --------- | ----- | ------ |
| `brk-cpp` | C source | preprocessed C |
| `brk-cc1` | preprocessed C | RISC-V assembly (`.s`) |
| `brk-as` | assembly (`.s`) | ELF64 relocatable object (`.o`) |
| `brk-ld` | objects and archives | ELF executable |

`brk-cc` is only a driver: it parses options, runs the components in the right
order, manages temporary files, and adds the default hosted libraries.  The
driver never compiles or links anything itself.  Each component can also be
run directly (for example `brk-cpp -E file.c`, `brk-cc1 -o file.s file.i`, or
`brk-as -o file.o file.s`).

The toolchain runs in BRK/RISC-V64 user space and does not depend on an
external `brk-as`/`brk-ld`.  Normal links are hosted and use this repository's
`libc.a`/`libgcc.a`; `-ffreestanding` keeps the self-contained raw-syscall
mode.

## Quick Start

Build user programs (including `/usr/bin/brk-cc`):

```sh
make -C brk-user
```

Regenerate the rootfs (this installs `brk-cc`, `brk-cpp`, `brk-cc1`, `brk-as`
and `brk-ld` to `/usr/bin`, creates `/bin/cc`, `/bin/cpp`, `/bin/cc1`,
`/bin/as` and `/bin/ld` symlinks, installs the standard header tree and
static archives, and copies `tests/` to `/home/tests`):

```sh
make -C brk-user rootfs CROSS_COMPILE=riscv64-unknown-elf-
make -C brk-user run CROSS_COMPILE=riscv64-unknown-elf-
```

In the BRK shell:

```sh
cc /home/tests/cc/hello.c -o /tmp/hello
/tmp/hello

cc /home/tests/cc/multi_a.c /home/tests/cc/multi_b.c -o /tmp/multi
/tmp/multi
```

Usage:

```text
cc [-c] [-E] [-S] [-o output] [-I dir] [-L dir] [-l name]
   [-fhosted|-ffreestanding] [-D name[=value]] [-U name]
   [--cco2-object] [-save-temps] [-v] input.c|input.s|input.o [...]
```

- If `-o` is not specified, the output is `a.out`
- Multiple `.c` files are compiled separately within the same invocation and then linked into a single executable
- `-S` compiles only and writes RISC-V assembly that `brk-as` can assemble
  (the output is also accepted by GNU `as` for these instructions)
- `-c` compiles only and writes a standard ELF64 `ET_REL` object; the legacy private `CCO2` format remains available with `--cco2-object`
- `.o` inputs are passed to the linker together with `.c` inputs
- `-L dir` adds an archive search directory; `-l name` links `libname.a`
  from those directories (then `/usr/lib`, `/usr/local/lib`, `/lib`)
- Archive members are extracted on demand, so an unused member is never
  pulled into the executable
- Hosted mode is the default: links add libc and libgcc automatically and use
  libc's `_start`; the on-target image installs the header tree and both
  archives
- `-ffreestanding` keeps the self-contained mode: raw-syscall builtins,
  `__cc_start`, and no implicit libc/libgcc
- `-fhosted` is accepted to force hosted mode explicitly (useful with `-c`)
- `-v` prints every stage command line; `-save-temps` keeps the intermediate
  `.i`/`.s` files next to the input instead of deleting them
- The output file is automatically set to `0755`
- `-S` writes complete, assemblable assembly (text, data, bss, symbol
  declarations and relocations), not just an instruction listing

## Preprocessor

Supported:

- Comments: `//`, `/* ... */`
- Line continuation: backslash + newline
- `#include "file"`: searches the source file's directory first, then `-I` paths
- `#include <file>`: searches `-I` paths and default paths
- Default include paths: `.`, `/usr/include`, `/usr/local/include`
- Object-like macros: `#define NAME value`, `#undef NAME`
- Function-like macros: `#define F(a,b) ...`; arguments are expanded before substitution
- Variadic macros: `#define F(...)`, `__VA_ARGS__`
- Conditional compilation: `#ifdef`, `#ifndef`, `#if`, `#elif`, `#else`, `#endif`
- `#if` supports integer and character constants (including escapes
  and `L`/`u`/`U` prefixes), `defined(NAME)`, `!`,
  arithmetic/comparison/bitwise operations/`&&`/`||`
- `#error`, `#warning`
- `#` stringification, `##` token pasting
- `#include_next`, `_Pragma`-free GNU `__COUNTER__`
- `__has_attribute` and `__has_builtin` in `#if`
- Macro-named `#include`, macro invocations spanning physical lines
- `#pragma once`, `#line`
- Built-in `__FILE__`, `__LINE__`, `__STDC__`, `__STDC_VERSION__`, `__DATE__`, `__TIME__`
- `-D name[=value]`, `-U name`, `-E`

Not supported:

- Headers that require inline assembly or full 128-bit `long double`

## Supported C Subset

Types:

- `void`, `char`, `short`, `int`, `long`, `long long`, `_Bool`
  (plain `char` and `long long` keep distinct type identity while
  sharing the RISC-V LP64 representation; `const`, `volatile` and
  `restrict` are tracked for type matching)
- `float`, `double` (`long double` temporarily uses the double representation)
- `signed` / `unsigned`
- Pointers, arrays (including multidimensional arrays), functions, function pointers
- `struct`, `union`, `enum`, `typedef`
- Bit-fields in structs/unions (named, unnamed and zero-width)
- Narrow, wide (`L`), `u`, `U` and `u8` character/string literals,
  including `\u`/`\U` universal character names in literals and
  identifiers
- `char` is **unsigned** by default (RISC-V psABI); `signed char` explicitly declares it signed

Declarations:

- Global variables, local variables, function definitions, function prototypes
- `extern` declarations at file scope and block scope
- `static` file-scope symbols and `static` local variables with persistent storage
- `__thread` and `_Thread_local` storage with TP-relative addressing
- Multiple declarators in one declaration, e.g. `int a, *p, b[4];`
- C99 tentative definitions and `_Bool` conversions
- GNU `typeof`/`__typeof__` and `__extension__`
- GNU `__attribute__((section("...")))`, `constructor` and `destructor`
- Declarations in `for (int i = 0; ...)`
- Calls to functions defined later (the compiler creates implicit function symbols;
  when the later definition has a non-integer return type, a visible prototype is required)
- Function pointers, e.g. `int (*fp)(int, int);`
- Functions returning function pointers, e.g. `int (*pick(int))(int, int);`
- Arrays of function pointers, function pointer members in structs
- Aggregate parameters and return values by value
- Any number of parameters/arguments (slots beyond the first eight go on the stack)

Statements:

- Blocks, `if/else`, `while`, `do-while`, `for`
- `switch` / `case` / `default`, with fallthrough and nested switch support
- GNU `case low ... high:` ranges, including unsigned switch conditions
- `goto` and labels, `goto *expr` computed goto and `&&label` addresses
- GNU `__label__` declarations with block-scoped labels
- `return`, `break`, `continue`
- Expression statements, empty statements

Expressions:

- Arithmetic: `+ - * / %` for integers; `+ - * /` for floating point
- Bitwise: `& | ^ << >> ~`
- Comparison: `== != < <= > >=` (integer and floating point)
- Logical: `&& || !` (floating-point operands use numeric truth)
- Assignment, compound assignment: `= += -= *= /= %= &= |= ^= <<= >>=`
- Increment/decrement: `++ --` (prefix/postfix, integers, floating point
  and complex)
- Ternary, comma, casts, `sizeof`
- GNU statement expressions `({ ...; expr; })`
- C99 `_Complex`/`__complex__` for `float`, `double` and `long double`
  (the latter uses the 8-byte double representation): arithmetic,
  comparisons, casts, `i`/`j` imaginary literals, `__builtin_complex`
  and LP64D function passing/return
- GNU `__attribute__((mode(...)))` sized integer/floating types and
  `__asm__("symbol")` symbol labels
- C11 `_Alignas`, `_Atomic` type specifiers (accepted), `typeof_unqual`
  and `__alignof__(expression)`
- GNU `$` and raw UTF-8 identifiers, binary integer literals
- K&R-style function definitions and C99 VLA parameter bounds using
  earlier parameter names
- Static initializers containing `&&label`, and one-evaluation GNU
  range designators for local aggregates
- GNU `__attribute__((cleanup(fn)))` on automatic variables
- Libc-backed builtins: `__builtin_memcpy`/`memmove`/`memset`/
  `memcmp`, the string functions, `malloc`/`calloc`/`realloc`/`free`,
  `__builtin_strdup`, `__builtin_abort` and `__builtin_exit`
- Math builtins: `__builtin_inf`/`huge_val`, `__builtin_nan`/`nans`,
  `__builtin_isinf`, `__builtin_isfinite`, `__builtin_fabs` and
  `__builtin_copysign`, including `<math.h>` `INFINITY`/`NAN`
- GNU overflow builtins: `__builtin_add_overflow`,
  `__builtin_sub_overflow`, `__builtin_mul_overflow`, their `_p`
  forms, and the explicitly typed `s`/`u` `l`/`ll` variants
- GNU bit builtins: `__builtin_bswap16/32/64`, `__builtin_clz`,
  `__builtin_ctz`, `__builtin_popcount`, `__builtin_ffs` and
  `__builtin_parity` with their `l`/`ll` variants; also `prefetch`,
  `assume_aligned`, `expect_with_probability`, `launder`, `trap`,
  `abs`/`labs`/`llabs` and `isnan`
- GNU `__builtin_types_compatible_p`, `__builtin_choose_expr`,
  `__builtin_object_size` and `__builtin_dynamic_object_size`
- GNU `__auto_type`, `__has_include`/`__has_include_next` and `_Pragma`
  (pragmas are accepted; packing pragmas do not alter layout)
- Address-of `&`, dereference `*`, array subscripting
- Member access `.` and `->` (including bit-fields and aggregate rvalues)
- Direct calls and indirect calls through function pointers (any argument count)
- Variadic functions: `...`, `va_list`, `va_start`, `va_arg`, `va_end`, `va_copy`

Initializers:

- Global scalars: integer and floating constant expressions
- Global `char[]`: string literals
- Global arrays: `{ ... }` constant lists (can infer `[]` length automatically)
- Global `struct` / `union`: `{ ... }` constant lists, with nesting support
- Global bit-field initializers
- Global multidimensional arrays, arrays of structs
- Global pointers: string literals, `0`, `&global`, array/function addresses
- Global function pointers: function addresses
- C99 compound literals at file and block scope, including file-scope
  aggregate copies from constant compound literals
- C99 chained designators such as `.a.b` and `.p[i].x`
- GNU range designators, e.g. `[1 ... 4] = value`
- GNU empty structs/unions, zero-length arrays, and initialization of
  flexible array members
- Local arrays/structs/unions:
  - `{ ... }` positional initialization
  - Nested `{ ... }`
  - `char[]` string initialization
  - Remaining parts not explicitly initialized are automatically zeroed
- Designated initializers: `.field = ...`, `[index] = ...`, including
  designators through anonymous struct/union members
- C99 `__func__`, plus `__FUNCTION__` and `__PRETTY_FUNCTION__`
- C11 `_Generic` with lvalue conversion, array/function decay and
  qualifier-aware association matching
- Brace elision: e.g. `int a[2][2] = {1,2,3,4};`
- Struct copy assignment: `a = b`

Not supported:

- `_Imaginary`; `long double` and `long double _Complex` use the 8-byte
  double representation, so they must not cross an ABI boundary that
  expects 128-bit long double
- All edge cases of mixing designated initializers with complex brace elision
- File-scope aggregate copy initialization from non-constant objects
- `__int128` and `__builtin_alloca`

Built-in functions (freestanding `-ffreestanding` mode; normal hosted links
call libc instead, so stdio buffering and errno are preserved):

```c
int write(int fd, const void *buf, long n);
int read(int fd, void *buf, long n);
int open(const char *path, int flags, ...);
int close(int fd);
void exit(int status);
int putchar(int c);
int puts(const char *s);
```

Freestanding programs (`-ffreestanding`) can use the regular `<stdio.h>`,
`<stdlib.h>`, `<unistd.h>`, `<fcntl.h>` and `<stdarg.h>` headers: the compiler
lowers the raw-syscall functions above to builtins.  Hosted programs (the
default) use the same headers and the libc implementations.

## Hosted libc programs

The rootfs ships the full libc header tree, `libc.a` and `libgcc.a` under
`/usr/include` and `/usr/lib`, so the on-target compiler can build ordinary
hosted programs:

```sh
cc hello.c -o hello
```

Hosted mode switches the callee side off the direct-syscall builtins, adds
`-lgcc`, and links libc's `_start` so that `argv`/`environ` are initialized and
`exit()` flushes stdio buffers.  Pass `-ffreestanding` to keep the
compiler-generated `__cc_start` and raw-syscall builtins instead.
See `tests/cc/hosted.c` and `tests/cc/hosted_libc.c` for coverage.

## Multi-File and Linking

Pass `-fpic` or `-fPIC` to generate position-independent objects: global
addresses are loaded through the GOT with `R_RISCV_GOT_HI20` plus a
`R_RISCV_PCREL_LO12_I` pair.  `-fpic` defines `__PIC__`/`__pic__` to 1 and
`-fPIC` defines them to 2.  Direct calls remain PC-relative.

`-pie` links a freestanding `-fpic` program as `ET_DYN` and emits a
`PT_DYNAMIC` section with `R_RISCV_RELATIVE` entries for GOT slots and
absolute data pointers.  The kernel applies those relocations when it
chooses the load base.  Hosted PIE is not supported yet because the
installed static libc is not built with `-fpic`.

`-shared` links a PIC object graph as a shared library.  It emits
`.dynsym`/`.dynstr`/`.hash`, `.rela.dyn`, `.rela.plt`, a GOT and a PLT.
Default-visible definitions are preemptible and resolved through
dynamic relocations and the PLT; hidden/internal definitions stay
local, and protected definitions are exported but bound locally.
GNU `visibility("default"/"protected"/"hidden"/"internal")` and
`alias("target")` attributes are supported.  Pass `-Bsymbolic` to bind
all definitions locally.  Undefined symbols become dynamic imports resolved
by the runtime loader.  `-soname NAME` records a `DT_SONAME`.

`-shared` switches `__thread`/`_Thread_local` accesses to the
global-dynamic TLS model by default.  The compiler emits a two-word TLS
descriptor and calls `__tls_get_addr`; the linker generates
`R_RISCV_TLS_DTPMOD64` and `R_RISCV_TLS_DTPREL64` relocations and a
`PT_TLS` template.  Use `-ftls-model=local-exec` to override the model
for a non-shared build, or `-ftls-model=global-dynamic` explicitly.
Local-exec TLS is rejected when linking a shared object, because the
shared library's TLS block offset is assigned by the runtime loader.

`-ftls-model=initial-exec` uses a GOT slot holding the TP-relative
offset: the link step emits `R_RISCV_TLS_TPREL64` for dynamic objects,
or writes the known offset for static/PIE output.  This works for
startup-loaded shared objects; a module loaded with `dlopen` that uses
its own initial-exec TLS is rejected by the runtime loader.  TLSDESC is
not implemented yet.

A dynamic executable uses `-dynamic-linker PATH` and normally
`-crt1 /usr/lib/crt1.o`; the driver then adds `-lc`, emits `PT_INTERP`,
`DT_NEEDED` and `PT_PHDR`, and leaves all dynamic relocation processing
to the interpreter.  Build the optional shared musl sysroot with
`make musl-shared`, then rerun `make rootfs`; it installs libc.so,
crt1.o and the `/lib/ld-musl-riscv64.so.1` symlink:

```sh
cc -shared -fpic -o libexample.so example.c
cc -fpic -dynamic-linker /lib/ld-musl-riscv64.so.1 \
    -crt1 /usr/lib/crt1.o main.c -L. -lexample -o example
```

`-rpath DIR` (or `-Wl,-rpath,DIR`) records a `DT_RUNPATH` entry, and
repeated options are joined with `:`.  The musl loader uses it to find
dependencies and modules passed to `dlopen` at runtime.

Multiple `.c` files in the same invocation are compiled as independent translation units and then merged by the built-in simple linker:

```sh
# Compile and link in one go
cc a.c b.c -o prog

# Separate compilation
cc -c a.c -o a.o
cc -c b.c -o b.o
cc a.o b.o -o prog

# Mix source files and object files
cc a.c b.o -o prog
```

`cc -c` writes standard ELF64 `ET_REL` RISC-V objects with `.text`, `.rodata`,
`.data`, `.bss`, `.init_array`, `.fini_array`, `.tdata`, `.tbss`, per-section
relocation tables, `.symtab`, `.strtab` and `.riscv.attributes`, using
`R_RISCV_HI20`, `R_RISCV_LO12_I`, `R_RISCV_JAL`, `R_RISCV_64`,
`R_RISCV_GOT_HI20`, `R_RISCV_PCREL_HI20/LO12_I/LO12_S`,
`R_RISCV_TPREL_*`, `R_RISCV_RELATIVE`, `R_RISCV_JUMP_SLOT` and related
relocations.  GNU `readelf`, `objdump` and `ld -r`
accept them.  For compatibility, `--cco2-object` still writes the old private
CCO2 format, and the linker continues to read CCO2 and CCO1 objects.

The built-in linker also reads GCC-produced ELF objects and static archives.
It supports the relocation forms used by the in-tree libc and libgcc:
`R_RISCV_BRANCH`, `R_RISCV_CALL(_PLT)`, `R_RISCV_PCREL_HI20/LO12_I/LO12_S`,
`R_RISCV_LO12_S`, `R_RISCV_RVC_BRANCH`, `R_RISCV_RVC_JUMP`, 32/64-bit absolute
data, and ADD/SUB data relocations.  This is what lets default hosted links
use libc and libgcc.  Executables place read-only data in a separate `R` segment
and emit `PT_TLS` for thread-local storage.

Linking rules:

- All external symbols other than `main` are resolved by name
- `extern` declarations produce only undefined symbols, resolved by definitions in other units
- `static` functions/global variables are emitted as local object symbols, so
  same-named statics in different translation units do not collide
- Each unit can have its own typedefs, tags, enumeration constants, and macros
- Runtime symbols `__cc_puts`, `__cc_memcpy`, and `__cc_memset` are injected uniformly by the linker
- String literals and `static` symbols are unit-local symbols and are not resolved by name across objects
- Duplicate external symbol definitions and unresolved references are reported as errors at link time
- The order of multiple input files does not affect the result

Staged work:

- Linker relaxation (the `R_RISCV_RELAX`/`R_RISCV_ALIGN` markers are skipped
  without shrinking code)
- Linker scripts/custom sections beyond the standard sections

## Generated Artifact ABI

Generated programs are:

- `ELF64`, `ET_EXEC` by default (`ET_DYN` for `-pie`/`-shared`), little-endian,
  `e_machine = EM_RISCV`
- Separate read+execute, read-only and read+write `PT_LOAD` segments
- Fixed load base address `0x10000` for `ET_EXEC`, with code starting at file
  offset `0x1000`; `ET_DYN` images use link-time address 0
- `e_flags` sets the LP64D float ABI and adds `EF_RISCV_RVC` when any linked
  input uses compressed instructions
- The entry point is `_start` in hosted mode (libc's `_start` calls
  `exit(main(argc, argv, envp))`); in `-ffreestanding` mode it is the
  compiler-generated `__cc_start`, which calls `main` and exits via
  `SYS_exit`
- System call numbers use BRK's POSIX.1-2024 numbering: `read=0, write=1, close=2, open=13, exit=49`.  `open()` is lowered to the kernel's `openat(AT_FDCWD, path, flags, mode)` entry.

Hosted code uses libc `puts`/`memcpy`/`memset`; freestanding code uses the
`__cc_puts`, `__cc_memcpy` and `__cc_memset` helpers injected by the linker.

The generated scalar, floating-point, aggregate and variadic calling
convention follows the RISC-V LP64D ELF psABI: integer/pointer arguments use
`a0`-`a7`, named `float`/`double` arguments use `fa0`-`fa7`, overflow arguments
go on the caller stack at `0(sp)`, small aggregates are classified by up to two
eight-byte words (including mixed integer/FP fields), and large aggregates use
a hidden result pointer.  See `docs/cc-internal-abi.md` for the exact rules and
the remaining `long double` gaps.

## Explicitly Unsupported Features

These limitations exist to keep the implementation sufficiently small:

- Chained designators, mixing with complex brace elision
- Global aggregate copy initialization
- Linker relaxation
- 128-bit `long double` (temporarily out of scope; the compiler and headers
  use an 8-byte double representation, so libc's `%Lf`/`strtold` ABI is not
  interoperable)
- POSIX APIs not yet present in libc (`assert.h`, `wchar.h`, `fenv.h`,
  `stdatomic.h`, `sigemptyset`, `fdopen`, `fgetpos`, ...)
- Inline assembly (`__asm__`) in `<sys/syscall.h>`; hosted programs normally
  use the libc wrappers instead

## Implementation Structure

The commands mirror the pipeline. `usr/bin/brk-cc/main.c` is the driver only; the
compiler core lives in `usr/lib/libbrkcc/` and is built into the build-only
`libbrkcc.a`, which all five commands link.  Its public header is
`usr/include/libbrkcc.h`; public types, functions and variables use the
`brkcc_` prefix, and enum constants use `BRKCC_`:

- `usr/bin/brk-cpp/main.c`: standalone preprocessor entry point
- `usr/bin/brk-cc1/main.c`: C front end / code generator entry point
- `usr/bin/brk-as/main.c`: assembler entry point
- `usr/bin/brk-ld/main.c`: linker entry point
- `usr/bin/brk-cc/main.c`: driver (option parsing, `fork`/`exec` of the stages,
  temporary files, default libraries)

Shared core:

- `usr/include/libbrkcc.h`: public shared types, symbol tables, and function declarations
- `usr/lib/libbrkcc/util.c`: memory allocation, error handling, and byte buffers
- `usr/lib/libbrkcc/lexer.c`: integer/character/string literals, identifiers, operators, comments, escapes
- `usr/lib/libbrkcc/preprocess.c`: macro tables, include search, conditional compilation, `#if` expression evaluation, and GCC-compatible predefined macros
- `usr/lib/libbrkcc/types.c`: `struct type`, `struct node`, global/local symbols, and scopes
- `usr/lib/libbrkcc/emit.c`: instruction encoding, pseudo-instructions, labels, relocations and the structured instruction-record list
- `usr/lib/libbrkcc/asm.c`: text assembly writer (`.text`/`.data`/`.bss`, symbols,
  data, and `%hi`/`%lo` relocations)
- `usr/lib/libbrkcc/asmparse.c`: text assembler parsing assembly into `struct unit`
- `usr/lib/libbrkcc/parser.c`: declaration, initializer, statement, and expression parsing; ignores GCC `__attribute__` annotations and supports flexible array members
- `usr/lib/libbrkcc/codegen.c`: stack-based evaluation; expression results are placed in `a0`, and lvalue addresses are placed in `a0`
- `usr/lib/libbrkcc/link.c`: merges text/data/bss from multiple units, resolves symbols, patches relocations and writes the executable; also archive search for `brk-ld`
- `usr/lib/libbrkcc/elf.c`: standard ELF64 `ET_REL` writer and general ELF input reader
- `usr/lib/libbrkcc/archive.c`: static `ar` archive reader and on-demand member extraction
- `usr/lib/libbrkcc/obj.c`: legacy CCO2 object serialization/deserialization (CCO1 reader compatible)
- `usr/include/`: the standard C and POSIX header tree installed by the rootfs build

To avoid the RISC-V `B-type` branch's ±4KB range limitation, conditional jumps are uniformly generated as:

```asm
b<inverse> +8
jal x0, target
```

Function calls use `jal ra, target`; calls through function pointers use `jalr ra, 0(t2)`.
Global variable/string addresses use `lui + addi` HI20/LO12 relocations, patched uniformly at link time.

## Development and Testing

Build only the host version (for quickly inspecting generated ELF files):

```sh
make -C brk-user cc-host
./brk-user/build/cc-host -ffreestanding -I brk-user/build/include \
    -I brk-user/usr/include -o /tmp/hello.elf brk-user/tests/cc/hello.c
riscv64-unknown-elf-readelf -h -l /tmp/hello.elf
```

The host driver looks for its stages in `build/cc-host-tools/`; they can
also be run directly to inspect one step, for example:

```sh
build/cc-host-tools/brk-cpp -I... hello.c -o /tmp/hello.i
build/cc-host-tools/brk-cc1 -ffreestanding -o /tmp/hello.s /tmp/hello.i
build/cc-host-tools/brk-as -o /tmp/hello.o /tmp/hello.s
build/cc-host-tools/brk-ld -ffreestanding -o /tmp/hello.elf /tmp/hello.o
```

The `BRK_CC_CPP`, `BRK_CC1`, `BRK_AS` and `BRK_LD` environment variables
override stage lookup when testing an alternative build.

`make cc-tests` boots BRK in QEMU and runs the on-target sources;
`make cc-link-tests` runs the host-side object/relocation/linker checks.
The linker fixture `tests/cc/link_tests.sh` covers ELF object structure,
standard relocations, archive extraction, a real libc.a + libgcc.a link,
CCO1/CCO2 compatibility, malformed objects, duplicate/undefined symbols and
the executable segment layout.  `tests/cc/abi_cross.c` is compiled by cc and
linked with a GCC-built `abi_gcc.o` inside BRK; the two halves call each
other to validate the LP64D register/stack/return conventions.

`tests/cc/` contains verified examples:

| File                             | Coverage                                                                        | Expected Output                      |
| -------------------------------- | ------------------------------------------------------------------------------- | ------------------------------------ |
| `hello.c`                        | Basic output                                                                    | `hello from cc`                      |
| `smoke.c`                        | Global arrays, loops, recursion, `putnum`                                       | `sum=` and `30`                      |
| `expr.c`                         | Pointers, compound assignment, `++/--`, `sizeof`, `argc`                        | Multiple lines of numbers            |
| `io.c`                           | `open/read/write/close`, conversions, bitwise operations                        | Multiple lines of numbers, `file-io` |
| `long.c`                         | 64-bit constants and `long/unsigned long`                                       | `1118`                               |
| `large.c`                        | Large stack frames, local offsets exceeding 12 bits                             | `999` and `512`                      |
| `pp.c`                           | Macros, conditional compilation, `#include`                                     | `pp-ok`, `43`, `1`, `45`             |
| `struct.c`                       | struct/union/enum/typedef, member access, struct copy                           | Multiple lines of numbers, `DCBA`    |
| `funcptr.c`                      | Function pointers, arrays of function pointers, returning function pointers     | Multiple lines of numbers            |
| `init.c`                         | Local array/struct initialization, nested initialization, string initialization | Multiple lines of numbers            |
| `ginit.c`                        | Global struct/array/pointer/function pointer initialization                     | Multiple lines of numbers            |
| `designated.c`                   | Designated initializers, brace elision, nested struct initialization            | Multiple lines of numbers            |
| `macros.c`                       | Function-like macros, variadic macros, nested expansion                         | Multiple lines of numbers            |
| `control.c`                      | `switch`/`case`/`default`/fallthrough/`goto`                                    | Multiple lines of numbers            |
| `varargs.c`                      | `va_list`/`va_start`/`va_arg`/`va_copy`, variadic function pointers             | Multiple lines of numbers            |
| `float.c`                        | Floating arithmetic, comparisons, casts, compound assignment, conditions        | `4 5 7 4 9`, etc.                    |
| `float_cast.c`                   | Toward-zero float casts and local double negation                               | `-2 1 -1`, `1 1`                     |
| `gaddr.c`                        | Constant address initializers (`&a[i]`, pointer + offset, `&s.field`)           | `20 30 30 6`                         |
| `blockfn.c`                      | Block-scope function declarations and function pointers                         | `5 6 7`                              |
| `byvalue.c`                      | Aggregate parameters/returns by value, large structs                            | `7`, `10`, `7 10`, etc.              |
| `bitfield.c`                     | Bit-field load/store/RMW, signed and wide fields                                | Multiple lines of numbers            |
| `abi.c`                         | LP64D FP/aggregate/stack argument and return classification                     | `3 1 2 3`, `12`, `66`, etc.          |
| `stdarg.c`                      | GCC-compatible `<stdarg.h>` int/long/double varargs                             | `10 14`                              |
| `abi_cross.c` + `abi_gcc.c`     | GCC/cc cross-calls: FP fallback, split aggregates, hidden returns, varargs        | Fourteen lines of ABI checks         |
| `hosted.c`                      | Default hosted link, libc headers/_start/stdio flush                             | `hosted 42 9`                        |
| `hosted_libc.c`                 | qsort, malloc, float printf, dirent, stdio file I/O through libc                 | Five lines of results                |
| `args.c`                         | More than eight arguments, stack and float/aggregate slots, varargs             | `55`, `55`, `39`, `43`, `10`, `45`   |
| `agg_deep.c`                     | Aggregate return with hidden slots plus a ninth stack argument                  | `10 35`, `30 105`, `10 35`           |
| `pp_float.c`                     | Decimal floating literals and suffixes                                          | `pp_float ok`                        |
| `pp_line.c`                      | `#pragma once`, `#line`, predefined macros                                      | `pp_line ok`                         |
| `front_float.c`                  | Front-end floating conversions, globals, loops and truth                        | Multiple lines of numbers            |
| `front_aggregate.c`              | Aggregate parameters, returns, function pointers, unions                        | Multiple lines of numbers            |
| `front_bitfield.c`               | Bit-field layout, unions, zero-width and padding                                | Multiple lines of numbers            |
| `front_static.c`                 | Static locals, nested statics, extern locals                                    | Multiple lines of numbers            |
| `front_manyargs.c`               | Nine-plus parameters and mixed argument slots                                   | `55`, `45`, `78`, `550`, `155`, `24` |
| `link_multi_a.c` + `link_multi_b.c` | Cross-unit data relocations, bss, static name collisions                        | `link`, `42`, etc.                   |
| `multi_a.c` + `multi_b.c`        | Multi-file linking, `extern`, `static` internal linkage                         | `multi`, `5`, `101`, `1`, `2`, `7`   |
| `multi_a.c` + `multi_b.c` (`-c`) | Separate compilation, object files, local symbols                               | Same as above                        |

After modifying the compiler, it is recommended to run at least `tests/cc/expr.c`, `tests/cc/struct.c`, `tests/cc/funcptr.c`, `tests/cc/init.c`, and `tests/cc/multi_a.c tests/cc/multi_b.c`.
