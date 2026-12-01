# brk-cc roadmap

This file tracks the staged effort to turn `brk-cc` into a complete C99
compiler with common GNU extensions and standard ELF support.

## Scope decisions

- C99 language and diagnostics; the C library is provided by musl.
- `long double` is temporarily out of scope and remains an 8-byte alias of
  `double`.
- Static TLS, PIC/shared objects and dynamic linking are in scope; static
  TLS, PIC/PIE, shared objects and dynamic linking landed with the ELF
  work; initial-exec TLS is implemented and TLSDESC remains future work.
- The default executable format remains the static BRK ELF image.  The
  optional shared musl sysroot (`make musl-shared`) enables dynamic
  executables and shared libraries.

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
10. Section-aware objects and executables: `.rodata`, `.init_array`,
    `.fini_array`, `.tdata`/`.tbss`, per-section relocation tables,
    read-only segments, `__attribute__((section))`,
    `__attribute__((constructor/destructor))`.
11. Static TLS: `__thread`/`_Thread_local`, `PT_TLS`, TP-relative
    relocations and initial thread-pointer setup in the kernel.
12. Static PIC code generation (`-fpic`/`-fPIC`) with GOT-based global
    addressing.
13. Static PIE (`-pie`): `ET_DYN`, `PT_DYNAMIC` and `R_RISCV_RELATIVE`
    relocations applied by the kernel.
14. Shared objects and dynamic linking: `-shared`, `.dynsym`/`.dynstr`/
    `.hash`, `PT_INTERP`, `DT_NEEDED`, `R_RISCV_64`/`R_RISCV_JUMP_SLOT`
    relocations and PLT/GOT stubs.
15. Shared-object TLS: global-dynamic `__thread` accesses through
    `__tls_get_addr`, TLS descriptors, `R_RISCV_TLS_DTPMOD64`/
    `R_RISCV_TLS_DTPREL64` and module TLS.  Static executables keep
    local-exec TLS.
16. ELF symbol visibility (`default`/`protected`/`hidden`/`internal`),
    GNU aliases, default-visible preemption through PLT/GOT, and
    `-Bsymbolic`.
17. GNU case ranges with signed and unsigned switch conditions.
18. GNU statement expressions, computed goto, label addresses and
    block-scoped `__label__` declarations.
19. GNU bit builtins (`bswap`, `clz`, `ctz`, `popcount`), type queries
    (`types_compatible_p`, `choose_expr`) and `object_size`.
20. `DT_RUNPATH` from `-rpath`/`-Wl,-rpath,`, and shared objects that
    the musl dynamic loader can `dlopen`/`dlsym`.
21. C99 `_Complex` for `float`, `double` and `long double` (the latter
    aliases the double representation): `i`/`j` imaginary literals,
    arithmetic, comparisons, conversions, initializers, GNU compound
    literals, `__builtin_complex`/`CMPLX`, and the LP64D complex ABI.
22. Initial-exec TLS through GOT-held `R_RISCV_TLS_TPREL64` offsets,
    including static, PIE and startup-loaded shared objects.
23. `va_arg` for small aggregates and by-reference aggregates, with
    the variadic integer convention.
24. GCC/RISC-V psABI bit-field layout: mixed base types, zero-width
    fields, packed structs and packed fields crossing allocation units.
25. GNU `__auto_type`, `__has_include`/`__has_include_next` and
    `_Pragma` (accepted and ignored; packing pragmas do not change
    layout).
26. Universal character names in narrow (UTF-8), wide, `u` (UTF-16)
    and `U` literals, including surrogate pairs.
27. C99 block-scoped struct/union/enum tags and declarator forms such as
    function-typed parameters, qualified array parameters and `[*]`.
28. Preprocessor character constants, ternary `?:`, macro rescanning
    across pasted names, and token separation after `##`.
29. Anonymous struct/union members and non-negative enums with an
    unsigned underlying type (including enum bit-fields).
30. `#pragma push_macro`/`pop_macro`, UTF-8 source decoding in wide
    literals, and dynamic relocations for function pointers to imports.
31. Forward-declared enums that keep one type object across the later
    definition, and attributes inside declarators.
32. GNU `__builtin_ffs`/`parity` variants, `prefetch`, `assume_aligned`,
    `expect_with_probability`, `launder`, `trap`, `abs` and `isnan`.
33. C99 flexible array member declaration, `sizeof` and trailing-storage
    access.
34. Universal character names in identifiers, with UTF-8 symbol names
    carried through the internal assembler.
35. C99 `__func__` and the GNU `__FUNCTION__`/`__PRETTY_FUNCTION__`
    aliases.
36. C11 `_Generic`, with `const`/`volatile`/`restrict` tracked in type
    identity and plain `char`/`long long` kept distinct.
37. GNU empty structs/unions, zero-length arrays, range designators,
    aggregate copies from constant compound literals, designators
    through anonymous members, and flexible-array initialization.
38. GNU overflow-checking builtins (`__builtin_add_overflow` and the
    subtract/multiply, `_p`, and explicitly typed variants).
39. `__attribute__((cleanup))` at block, return, break, continue,
    `for`-scope and `goto` exits, including backward gotos.
40. External GNU RISC-V object relocations: `TPREL_ADD`, the correct
    `R_RISCV_32_PCREL` number, and `SET8`/`SET16`/`SET32`.  GCC
    local-exec and global-dynamic TLS objects link and run.
41. Math builtins needed by `<math.h>`: `__builtin_inf`/`huge_val`,
    `__builtin_nan`/`nans`, `__builtin_isinf`, `__builtin_isfinite`,
    `__builtin_fabs` and `__builtin_copysign`, with float and double
    `INFINITY`/`NAN` macros working.
42. Self-hosting prerequisites: `-idirafter`/`-isystem` with a separate
    after-path search list, escaped and wide character constants in
    `#if`, local names visible in their own initializers, and
    aggregate-to-`void` casts.  All five tools (driver, preprocessor,
    compiler, assembler and linker) now compile with brk-cc and the
    self-built toolchain runs on target.
43. Function-like macros in `#if` with nested macro arguments, and
    `offsetof`-style address constants in array sizes.  Lua 5.5.1
    builds as a dynamic musl program and runs a script exercising
    tables, closures and formatted output.
44. GNU `__attribute__((mode(...)))` for `QI`/`HI`/`SI`/`DI`/`word`/
    `pointer` integer typedefs, `SF`/`DF` floating types, and struct
    members.
45. Dynamic musl links accept the usual stub libraries (`-lm`, `-ldl`,
    `-lpthread`, `-lrt`, `-lutil`, `-lresolv`, `-lcrypt`) whose symbols
    live in `libc.so`.
46. TCC tests2 compatibility sweep: `$`/UTF-8 identifiers, binary
    literals, libc-backed builtins (`memcpy`/string/allocation/abort),
    `_Alignas` and `__alignof__(expr)`, `typeof_unqual`/`_Atomic`,
    parameter array qualifiers, composite pointer types for `?:`,
    array decay in `_Generic` associations, scoped enumerators and
    typedefs, block-scope function declarations, `__asm__` symbol
    labels, zero-length/tentative arrays, unsigned case ranges and
    empty aggregate locals/calls.
47. K&R-style function definitions, VLA parameter bounds that refer to
    earlier parameters, compatible VLA/fixed array types, and
    prototype-scoped parameter tags that remain visible in the body.
48. Static initializers taking the address of a function label, and
    GNU range designators that evaluate a local initializer once per
    range and copy it to each designated element.

## Remaining C99 work

- `_Imaginary` (an optional C99 feature; rejected explicitly).
- Remaining initializer edge cases, especially continuation after a
  nested designator such as `[1][0][1] = x, y, z`.
- Remaining integer conversion rules.
- Signedness and unsigned arithmetic in `#if` expressions.

## Remaining GNU work

- Extended inline asm (basic asm statements, asm goto and operands) and
  `__int128`.
- `__builtin_alloca` (needs a separate allocation area because
  expression codegen keeps temporaries at SP-relative offsets).

## Remaining ELF/linker work

- COMDAT groups and `.comment` handling.
- Weak/common merging and absolute symbols.
- Remaining relocations: `PLT32`, TLSDESC, `SET6`/`SUB6` and
  `SET_ULEB128`/`SUB_ULEB128`.
- Symbol versioning.
- TLSDESC for dynamic `dlopen` modules.

## Verification gates

- `c-testsuite`, selected GCC C99 tests and TCC `tests/tests2`.
  Current `c-testsuite` single-exec result: all 220 fixtures compile
  and exit successfully; 219 match their expected output exactly.  The
  only output mismatch is the 128-bit `long double` ABI fixture.
- Existing `tests/cc` fixtures, including the new C99/GNU cases.
- TCC `tests2`: 132 of 147 sources compile with brk-cc.  The 15
  remaining are extended inline asm, `<stdatomic.h>`, nested
  designator continuation, and tests TCC itself skips on this target
  (x86 fastcall, ARM/Windows asm, implicit-int and non-standard array
  assignment).  Selected compiled tests match their `.expect` output,
  including the range/struct initializer tests.
- `readelf`, `objdump`, `nm`, `ar` and `ld -r` format checks, plus
  optional linking of GNU RISC-V TLS objects.
- On-target `brk-cc` compile/run, the self-built toolchain, Lua 5.5.1,
  and eventually a full on-target rebuild of the compiler.
