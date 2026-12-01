# brk-cc roadmap

This file tracks the staged effort to turn `brk-cc` into a complete C99
compiler with common GNU extensions and standard ELF support.

## Scope decisions

- C99 language and diagnostics; the C library is provided by musl.
- `long double` is temporarily out of scope and remains an 8-byte alias of
  `double`.
- TLS, PIC/shared objects and dynamic linking are in scope, but land after
  the static C99/ELF work.
- The default executable format remains the static BRK ELF image until a
  dynamic loader exists in the kernel/rootfs.

## Completed bring-up

1. `_Bool`, hexadecimal floating constants and `-std=c99/gnu99/...`.
2. Block-scope compound literals and chained designated initializers.
3. C99 tentative definitions, GNU `typeof` and variable-length arrays.
4. Common GNU builtins (`offsetof`, `constant_p`, `expect`, `unreachable`).
5. Standard ELF improvements: `.note.GNU-stack`, `PT_GNU_STACK` and
   `SHN_COMMON` input symbols.
6. File-scope compound literals, packed/aligned attributes and the GNU
   `weak` attribute.
7. Static PIC object input via linker-synthesized GOT entries
   (`R_RISCV_GOT_HI20`).
8. GNU preprocessor operators (`__COUNTER__`, `__has_*`,
   `#include_next`), `_Static_assert`, `_Alignof` and C99 inline
   definitions as weak symbols.
9. C99 integer literal typing from base and suffix.

## Remaining C99 work

- Wide/prefixed character and string literals, universal character names.
- `_Complex` and `_Imaginary` (or an explicit conformance exception).
- File-scope compound literals and remaining initializer edge cases.
- Complete C99 integer literal typing and integer conversion rules.
- C99 `inline` linkage semantics and remaining constraint diagnostics.
- `va_arg` for aggregates.
- Complete bit-field psABI layout.

## Remaining GNU work

- Remaining `__attribute__` semantics (`section`, `alias`, `visibility`,
  `constructor`, `destructor`, `cleanup`).
- Statement expressions, local labels, case ranges and computed goto.
- Extended inline asm, `__int128`, `__auto_type`, `__thread`.
- Remaining builtins (`bswap`, `clz`, `ctz`, `popcount`, overflow,
  `types_compatible_p`, `choose_expr`, `object_size`, `alloca`).
- `#include_next`, `_Pragma`, `__has_include`, `__COUNTER__`.

## Remaining ELF/linker work

- A real section table in `struct brkcc_unit`: `.rodata`, `.init_array`,
  `.fini_array`, `.tdata`, `.tbss`, `.comment` and COMDAT groups.
- Symbol visibility, aliases, weak/common merging and absolute symbols.
- Relocations used by PIC/TLS: `GOT_HI20`, `TLS_*`, `SET*`, `PLT32`.
- Section-aware executable layout and read-only segments.
- PIC code generation, TLS addressing models and dynamic linking once the
  kernel/loader supports `PT_INTERP` and shared objects.

## Verification gates

- `c-testsuite`, selected GCC C99 tests and TCC `tests/tests2`.
- Existing `tests/cc` fixtures, including the new C99 cases.
- `readelf`, `objdump`, `nm`, `ar` and `ld -r` format checks.
- On-target `brk-cc` compile/run and, eventually, self-hosting.
