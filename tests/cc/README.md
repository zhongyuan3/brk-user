# cc tests

These source files are copied to `/home/tests/cc/` in the image by `brk-user/scripts/mkrootfs.sh`.

The compiler defaults to hosted mode: a normal link adds `libc.a` and
`libgcc.a` and uses libc's `_start`.  The freestanding fixtures below pass
`-ffreestanding` explicitly so they keep using the raw-syscall builtins and
`__cc_start`; the hosted fixtures omit the flag.  After booting BRK:


```sh
cc -ffreestanding /home/tests/cc/hello.c -o /tmp/hello
/tmp/hello

cc -ffreestanding /home/tests/cc/smoke.c -o /tmp/smoke
/tmp/smoke

cc -ffreestanding /home/tests/cc/expr.c -o /tmp/expr
/tmp/expr

cc -ffreestanding /home/tests/cc/io.c -o /tmp/io
/tmp/io hello

cc -ffreestanding /home/tests/cc/long.c -o /tmp/long
/tmp/long

cc -ffreestanding /home/tests/cc/large.c -o /tmp/large
/tmp/large

cc -ffreestanding /home/tests/cc/pp.c -o /tmp/pp
/tmp/pp

cc -ffreestanding /home/tests/cc/struct.c -o /tmp/struct
/tmp/struct

cc -ffreestanding /home/tests/cc/funcptr.c -o /tmp/funcptr
/tmp/funcptr

cc -ffreestanding /home/tests/cc/init.c -o /tmp/init
/tmp/init

cc -ffreestanding /home/tests/cc/ginit.c -o /tmp/ginit
/tmp/ginit

cc -ffreestanding /home/tests/cc/designated.c -o /tmp/designated
/tmp/designated

cc -ffreestanding /home/tests/cc/macros.c -o /tmp/macros
/tmp/macros

cc -ffreestanding /home/tests/cc/control.c -o /tmp/control
/tmp/control

cc -ffreestanding /home/tests/cc/varargs.c -o /tmp/varargs
/tmp/varargs

cc -ffreestanding /home/tests/cc/multi_a.c /home/tests/cc/multi_b.c -o /tmp/multi
/tmp/multi

# Separate compilation / object files
cc -ffreestanding -c /home/tests/cc/multi_a.c -o /tmp/a.o
cc -ffreestanding -c /home/tests/cc/multi_b.c -o /tmp/b.o
cc -ffreestanding /tmp/a.o /tmp/b.o -o /tmp/multi_obj
/tmp/multi_obj

# ABI and standard stdarg
cc -ffreestanding /home/tests/cc/abi.c -o /tmp/abi
/tmp/abi
cc -ffreestanding /home/tests/cc/stdarg.c -o /tmp/stdarg
/tmp/stdarg

# Cross-compiler ABI (abi_cross.c is compiled by cc, abi_gcc.o by GCC)
cc -ffreestanding /home/tests/cc/abi_cross.c /home/tests/abi_gcc.o -o /tmp/abi_cross
/tmp/abi_cross

# Hosted libc programs
cc /home/tests/cc/hosted.c -o /tmp/hosted
/tmp/hosted
cc /home/tests/cc/hosted_libc.c -o /tmp/hosted_libc
/tmp/hosted_libc

# Preprocessor additions
cc -ffreestanding /home/tests/cc/pp_float.c -o /tmp/pp_float
/tmp/pp_float
cc -ffreestanding /home/tests/cc/pp_line.c -o /tmp/pp_line
/tmp/pp_line

# Code-generation additions
cc -ffreestanding /home/tests/cc/float.c -o /tmp/float
/tmp/float
cc -ffreestanding /home/tests/cc/byvalue.c -o /tmp/byvalue
/tmp/byvalue
cc -ffreestanding /home/tests/cc/bitfield.c -o /tmp/bitfield
/tmp/bitfield
cc -ffreestanding /home/tests/cc/args.c -o /tmp/args
/tmp/args
cc -ffreestanding /home/tests/cc/agg_deep.c -o /tmp/agg_deep
/tmp/agg_deep
cc -ffreestanding /home/tests/cc/float_cast.c -o /tmp/float_cast
/tmp/float_cast

# Global address constants and block-scope function declarations
cc -ffreestanding /home/tests/cc/gaddr.c -o /tmp/gaddr
/tmp/gaddr
cc -ffreestanding /home/tests/cc/blockfn.c -o /tmp/blockfn
/tmp/blockfn

# C99 core fixtures
cc -std=c99 -ffreestanding /home/tests/cc/c99_core.c -o /tmp/c99_core
/tmp/c99_core
cc -std=c99 -ffreestanding /home/tests/cc/c99_compound.c -o /tmp/c99_compound
/tmp/c99_compound
cc -std=c99 -ffreestanding /home/tests/cc/c99_tentative.c -o /tmp/c99_tentative
/tmp/c99_tentative
cc -std=c99 -ffreestanding /home/tests/cc/c99_vla.c -o /tmp/c99_vla
/tmp/c99_vla
cc -std=gnu99 -ffreestanding /home/tests/cc/gnu_builtin.c -o /tmp/gnu_builtin
/tmp/gnu_builtin
cc -std=c99 -ffreestanding /home/tests/cc/c99_wchar.c -o /tmp/c99_wchar
/tmp/c99_wchar
cc -std=c99 -ffreestanding /home/tests/cc/c99_compound_static.c -o /tmp/c99_compound_static
/tmp/c99_compound_static
cc -std=gnu99 -ffreestanding /home/tests/cc/gnu_attr.c -o /tmp/gnu_attr
/tmp/gnu_attr
cc -std=gnu99 -ffreestanding /home/tests/cc/gnu_weak_a.c /home/tests/cc/gnu_weak_b.c -o /tmp/gnu_weak
/tmp/gnu_weak
cc -std=gnu99 -ffreestanding /home/tests/cc/pp_gnu.c -o /tmp/pp_gnu
/tmp/pp_gnu
cc -std=c11 -ffreestanding /home/tests/cc/c11_static_assert.c -o /tmp/c11_static_assert
/tmp/c11_static_assert
cc -std=c99 -ffreestanding /home/tests/cc/c99_inline_a.c /home/tests/cc/c99_inline_b.c -o /tmp/c99_inline
/tmp/c99_inline
cc -std=c99 -ffreestanding /home/tests/cc/c99_literals.c -o /tmp/c99_literals
/tmp/c99_literals
cc -std=gnu99 -ffreestanding /home/tests/cc/c99_tls.c -o /tmp/c99_tls
/tmp/c99_tls
cc -std=gnu99 -ffreestanding /home/tests/cc/gnu_ctor.c -o /tmp/gnu_ctor
/tmp/gnu_ctor
cc -std=gnu99 -ffreestanding /home/tests/cc/gnu_alias.c -o /tmp/gnu_alias
/tmp/gnu_alias
cc -std=gnu99 -ffreestanding /home/tests/cc/gnu_case_range.c -o /tmp/gnu_case_range
/tmp/gnu_case_range
cc -std=gnu99 -ffreestanding /home/tests/cc/gnu_stmt_expr.c -o /tmp/gnu_stmt_expr
/tmp/gnu_stmt_expr
cc -std=gnu99 -ffreestanding /home/tests/cc/gnu_computed_goto.c -o /tmp/gnu_computed_goto
/tmp/gnu_computed_goto
cc -std=gnu99 -ffreestanding /home/tests/cc/gnu_local_label.c -o /tmp/gnu_local_label
/tmp/gnu_local_label
cc -std=gnu99 -ffreestanding /home/tests/cc/gnu_builtin_bits.c -o /tmp/gnu_builtin_bits
/tmp/gnu_builtin_bits
cc -std=gnu99 -ffreestanding /home/tests/cc/c99_logic.c -o /tmp/c99_logic
/tmp/c99_logic
cc -std=gnu99 -ffreestanding /home/tests/cc/c99_complex.c -o /tmp/c99_complex
/tmp/c99_complex
cc -std=gnu99 -ffreestanding -ftls-model=initial-exec \
   /home/tests/cc/gnu_tls_ie.c -o /tmp/gnu_tls_ie
/tmp/gnu_tls_ie
cc -std=gnu99 -ffreestanding /home/tests/cc/c99_va_aggregate.c -o /tmp/c99_va_aggregate
/tmp/c99_va_aggregate
cc -std=gnu99 -ffreestanding /home/tests/cc/c99_bitfield_layout.c -o /tmp/c99_bitfield_layout
/tmp/c99_bitfield_layout
cc -std=gnu99 -ffreestanding /home/tests/cc/gnu_auto.c -o /tmp/gnu_auto
/tmp/gnu_auto
cc -std=gnu99 -ffreestanding /home/tests/cc/gnu_has_include.c -o /tmp/gnu_has_include
/tmp/gnu_has_include
cc -std=gnu99 -ffreestanding /home/tests/cc/gnu_pragma.c -o /tmp/gnu_pragma
/tmp/gnu_pragma
cc -std=gnu99 -ffreestanding /home/tests/cc/c99_ucn.c -o /tmp/c99_ucn
/tmp/c99_ucn
cc -std=gnu99 -ffreestanding /home/tests/cc/c99_tag_scope.c -o /tmp/c99_tag_scope
/tmp/c99_tag_scope
cc -std=gnu99 -ffreestanding /home/tests/cc/gnu_macro_rescan.c -o /tmp/gnu_macro_rescan
/tmp/gnu_macro_rescan
cc -std=gnu99 -ffreestanding /home/tests/cc/abi_odd_word.c -o /tmp/abi_odd_word
/tmp/abi_odd_word
cc -std=gnu99 -ffreestanding /home/tests/cc/c99_enum_bitfield.c -o /tmp/c99_enum_bitfield
/tmp/c99_enum_bitfield
cc -std=gnu99 -ffreestanding /home/tests/cc/gnu_anon_member.c -o /tmp/gnu_anon_member
/tmp/gnu_anon_member
cc -std=gnu99 -ffreestanding /home/tests/cc/gnu_pragma_macro.c -o /tmp/gnu_pragma_macro
/tmp/gnu_pragma_macro
cc -std=gnu99 -ffreestanding /home/tests/cc/c99_wide_utf8.c -o /tmp/c99_wide_utf8
/tmp/c99_wide_utf8
cc -std=gnu99 -ffreestanding /home/tests/cc/c99_forward_enum.c -o /tmp/c99_forward_enum
/tmp/c99_forward_enum
cc -std=gnu99 -ffreestanding /home/tests/cc/gnu_attr_decl.c -o /tmp/gnu_attr_decl
/tmp/gnu_attr_decl
cc -std=gnu99 -ffreestanding /home/tests/cc/gnu_builtin_more.c -o /tmp/gnu_builtin_more
/tmp/gnu_builtin_more
cc -std=gnu99 -ffreestanding /home/tests/cc/c99_flex_array.c -o /tmp/c99_flex_array
/tmp/c99_flex_array
cc -std=gnu99 -ffreestanding /home/tests/cc/c99_ucn_ident.c -o /tmp/c99_ucn_ident
/tmp/c99_ucn_ident
cc -std=gnu99 -ffreestanding /home/tests/cc/c99_func_name.c -o /tmp/c99_func_name
/tmp/c99_func_name
cc -std=gnu11 -ffreestanding /home/tests/cc/c11_generic.c -o /tmp/c11_generic
/tmp/c11_generic
cc -std=gnu99 -ffreestanding /home/tests/cc/gnu_init_ext.c -o /tmp/gnu_init_ext
/tmp/gnu_init_ext
cc -std=gnu99 -ffreestanding /home/tests/cc/gnu_builtin_overflow.c -o /tmp/gnu_builtin_overflow
/tmp/gnu_builtin_overflow
cc -std=gnu99 -ffreestanding /home/tests/cc/gnu_cleanup.c -o /tmp/gnu_cleanup
/tmp/gnu_cleanup
cc -std=gnu99 -ffreestanding /home/tests/cc/c99_local_selfref.c -o /tmp/c99_local_selfref
/tmp/c99_local_selfref
cc -std=gnu99 -ffreestanding /home/tests/cc/pp_char_if.c -o /tmp/pp_char_if
/tmp/pp_char_if
cc -std=gnu99 -ffreestanding /home/tests/cc/gnu_math_builtins.c -o /tmp/gnu_math_builtins
/tmp/gnu_math_builtins
cc -std=gnu99 -ffreestanding /home/tests/cc/c11_alignas.c -o /tmp/c11_alignas
/tmp/c11_alignas
cc -std=gnu99 -ffreestanding /home/tests/cc/gnu_ident_literals.c -o /tmp/gnu_ident_literals
/tmp/gnu_ident_literals
cc -std=gnu99 -ffreestanding /home/tests/cc/c11_qualifiers.c -o /tmp/c11_qualifiers
/tmp/c11_qualifiers
cc -std=gnu99 -ffreestanding /home/tests/cc/gnu_scope.c -o /tmp/gnu_scope
/tmp/gnu_scope
cc -std=gnu99 -ffreestanding /home/tests/cc/gnu_asm_label.c -o /tmp/gnu_asm_label
/tmp/gnu_asm_label
cc -std=gnu99 -ffreestanding /home/tests/cc/c99_vla_param.c -o /tmp/c99_vla_param
/tmp/c99_vla_param
cc -std=gnu99 -ffreestanding /home/tests/cc/c99_old_func.c -o /tmp/c99_old_func
/tmp/c99_old_func
cc -std=gnu99 -ffreestanding /home/tests/cc/gnu_label_init.c -o /tmp/gnu_label_init
/tmp/gnu_label_init
cc -std=gnu99 -ffreestanding /home/tests/cc/gnu_range_init.c -o /tmp/gnu_range_init
/tmp/gnu_range_init
cc -std=gnu99 -ffreestanding /home/tests/cc/c99_offsetof_array.c -o /tmp/c99_offsetof_array
/tmp/c99_offsetof_array
cc -std=gnu99 -ffreestanding /home/tests/cc/gnu_mode_attr.c -o /tmp/gnu_mode_attr
/tmp/gnu_mode_attr
cc -fpic -std=gnu99 -ffreestanding /home/tests/cc/gnu_pic.c -o /tmp/gnu_pic
/tmp/gnu_pic
cc -fpic -pie -std=gnu99 -ffreestanding /home/tests/cc/gnu_pic.c -o /tmp/gnu_pie
/tmp/gnu_pie
cc -shared -fpic -std=gnu99 -ffreestanding /home/tests/cc/gnu_shared.c -o /tmp/libshared.so
cc -shared -fpic -std=gnu99 -ffreestanding /home/tests/cc/gnu_tls_shared.c -o /tmp/libtls_shared.so
cc -shared -fpic -std=gnu99 -ffreestanding /home/tests/cc/gnu_visibility.c -o /tmp/libvisibility.so
cc -fpic -dynamic-linker /lib/ld-musl-riscv64.so.1 -crt1 /usr/lib/crt1.o \
   /home/tests/cc/dyn_shared.c -L/tmp -lshared -o /tmp/dyn_shared
/tmp/dyn_shared
# TLS shared-object example (copy libtls_shared.so into the image as
# /lib/libtls_shared.so first):
# cc -fpic -dynamic-linker /lib/ld-musl-riscv64.so.1 -crt1 /usr/lib/crt1.o \
#    /home/tests/cc/gnu_tls_dynamic.c -L/tmp -ltls_shared -o /tmp/tls_dynamic
# /tmp/tls_dynamic

# Dynamic executable example (requires the shared musl sysroot installed
# in the image; see `make musl-shared`):
# cc -fpic -dynamic-linker /lib/ld-musl-riscv64.so.1 \
#    -crt1 /usr/lib/crt1.o /home/tests/cc/hosted.c -o /tmp/dynamic_hosted
cc /home/tests/cc/hosted_builtins.c -o /tmp/hosted_builtins
/tmp/hosted_builtins

# Front-end feature fixtures
cc -ffreestanding /home/tests/cc/front_float.c -o /tmp/front_float
/tmp/front_float
cc -ffreestanding /home/tests/cc/front_aggregate.c -o /tmp/front_aggregate
/tmp/front_aggregate
cc -ffreestanding /home/tests/cc/front_bitfield.c -o /tmp/front_bitfield
/tmp/front_bitfield
cc -ffreestanding /home/tests/cc/front_static.c -o /tmp/front_static
/tmp/front_static
cc -ffreestanding /home/tests/cc/front_manyargs.c -o /tmp/front_manyargs
/tmp/front_manyargs

# Cross-unit ELF/relocation fixture
cc -ffreestanding /home/tests/cc/link_multi_a.c /home/tests/cc/link_multi_b.c -o /tmp/link_multi
/tmp/link_multi

# Assembly listing mode
cc -ffreestanding -S /home/tests/cc/hello.c -o /tmp/hello.s
```

Expected results:

- `hello`: `hello from cc`
- `c11_generic`: `22021234110001`
- `gnu_init_ext`: `11113458111057770`
- `gnu_builtin_overflow`: `1103111011111101`
- `gnu_cleanup`: `21723182319abcxyz0baXbcaX01z`
- `pp_char_if`: `101111`
- `gnu_math_builtins`: `1111111111`
- `c11_alignas`: `1111111`
- `gnu_ident_literals`: `121`
- `c11_qualifiers`: `1111111`
- `gnu_scope`: `01020`
- `gnu_asm_label`: `74`
- `c99_vla_param`: `1`
- `c99_old_func`: `45`
- `gnu_label_init`: `B`
- `gnu_range_init`: `1122`
- `hosted_builtins`: `142171`
- `smoke`:

  ```text
  sum=
  30
  ```

- `expr`: in order, `20`, `13`, `3`, `8`, `4`, `2`, `5 7`, `hi`, `abc`,
  `4 16 1`, `55`, `123`, `1`
- `io hello`: starts with `8`, followed by `file-io`, then `8 4 -4`, etc.;
  the last line is `2 /tmp/io` and `hello`
- `long`: `1118`
- `large`: `999` and `512`
- `pp`: `pp-ok`, `43`, `1`, `45`
- `struct`: `7`, `10`, `10`, `A`, `42`, `DCBA`, `0 5 6`, `8 4 12`, `7 0`
- `funcptr`: `15`, `5`, `123`, `15`, `-1`, `23 17`, `3`
- `init`: `6`, `hi`, `15`, `15 ab`, `9`, `10`, `hi`, `7`, `30 xy`
- `ginit`: `15 ab`, `5 b`, `60`, `10`, `global`, `x`, `y`, `5`, `DCBA`, `5`
- `designated`: `7 8 ab`, `1 2 cd`, `3`, `10 0 20 30 0`, `1 2 3 4`,
  `1 a`, `3 b`, `5 0 lo`, `0 2 0 9`, `5 6 7 8`, `9 x`, `11 y`
- `macros`: `5`, `9`, `16`, `10`, `7`, `9`, `11`, `9`, `6`, `5`, `macros`
- `control`: `10 20 20 6 99`, `3 2 13 10`, `406`, `10`
- `varargs`: `42`, `15`, `0`, `15`, `1`, `alpha`, `beta`, `gamma`,
  `5-mid-7`
- `multi`: `multi`, `5`, `101`, `1`, `2`, `7`
- `multi_obj`: the same as `multi`; both `.o` files contain a same-named `static helper`,
  used to verify that local symbols do not conflict
- `abi`: `3 1 2 3`, `12`, `66`, `4 6`, `45`, `66`, `10`, `55`, `66`, `58`,
  `88`, `42`
- `stdarg`: `10 14`
- `abi_cross`: `3 5`, `36`, `14`, `600`, `650`, `45`, `12`, `100`, `94`,
  `39`, `58`, `45`, `291`, `855`
- `hosted`: `hosted 42 9`
- `hosted_libc`: `qsort 1a 2b 3c`, `malloc heap`, `sqrt 3.0`,
  `dirent 3`, `read file 7`
- `pp_float`: `pp_float ok`
- `pp_line`: `pp_line ok`
- `float`: `4 5 7 4 9`, `3 4 1 1 1 1 0`, `8 6`, `3 3 3`, `1 1 1`
- `byvalue`: `7`, `10`, `7 10`, `10 13`, `10 14`, `8 11`
- `bitfield`: `5 17 -3 1`, `7 0 1 -8 7`, `0`, `0`, `123 9 456`,
  `1 579`, `7 -3 1 -6`, `18 703710 155`
- `args`: `55`, `55`, `39`, `43`, `10`, `45`
- `agg_deep`: `10 35`, `30 105`, `10 35`
- `float_cast`: `-2 1 -1`, `1 1`
- `gaddr`: `20 30 30 6`
- `blockfn`: `5 6 7`
- `front_float`: `1 -2 -6 2 -1 4 1`, `-1 6 1 4 8 8`, `-2`, `6`, `5`,
  `3 9`, `0 0 1 1 7`, `63`, `3 6`, `3 2`, `3 11`, `2`, `3`, `125`
- `front_aggregate`: `13 24`, `3 103`, `170`, `13 24`, `8 16 4`, `1`, `3 6`
- `front_bitfield`: `8`, `0 15 6 74565`, `25859`, `-3 12 1`, `8`, `4 4`,
  `6 31 2`, `120 121 4`
- `front_static`: `1 2 3`, `100`, `10 20`, `13 1 2 3`, `13 1 2 3`,
  `2 3 11`, `7`, `8`, `5 6`
- `front_manyargs`: `55`, `45`, `78`, `550`, `155`, `24`
- `link_multi`: `link`, `42`, `5`, `1`, `2`, `10`, `20`, `ab`, `17`, `0`, `0`,
  `cross`
- `hello.s`: a readable `.text` listing containing `main:` and RISC-V mnemonics

`pp.c` depends on the installed `<stdio.h>` headers and `pp.h` in the same directory, so the rootfs build script must first
install the headers and copy the entire `tests/` directory.

Host-side CCO2, relocation, malformed-object and ELF-layout checks live in
`link_tests.sh`; run them without booting BRK:

```sh
make cc-host HOSTCC=gcc
make cc-link-tests
```
