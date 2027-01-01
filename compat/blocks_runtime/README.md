# BlocksRuntime (D11)

Source: `upstream/darling/src/external/compiler-rt/lib/BlocksRuntime/` in the
local read-only Darling checkout (compiler-rt).  Darling itself is never run;
only the MIT-licensed compiler-rt BlocksRuntime sources are compiled and linked
as host code into `macho-run`.

## Files and provenance

- `Block.h` — copied verbatim (Apple 2008-2010 MIT header preserved).
- `Block_private.h` — copied verbatim (Apple 2008-2010 MIT header preserved).
- `runtime.c` — copied verbatim (Apple 2008-2010 MIT header preserved).
- `data.c` — copied verbatim from upstream (defines `_NSConcreteStackBlock`,
  `_NSConcreteMallocBlock`, `_NSConcreteAutoBlock`, `_NSConcreteFinalizingBlock`,
  `_NSConcreteGlobalBlock`, `_NSConcreteWeakBlockVariable` and `_Block_copy_error`;
  MIT header preserved).  Upstream's comment mentions omitting `data.c` inside a
  full libSystem containing duplicate class symbols; `macho-run` has no separate
  Objective-C libSystem copy of these arrays, so `data.o` is linked exactly once.
- `config.h` — Linux host configuration written for this integration.

## Linux adaptation

Upstream `config.h` enables `HAVE_OSATOMIC_COMPARE_AND_SWAP_INT`,
`HAVE_OSATOMIC_COMPARE_AND_SWAP_LONG`, `HAVE_LIBKERN_OSATOMIC_H`,
`HAVE_AVAILABILITY_MACROS_H` and `HAVE_TARGET_CONDITIONALS_H`, which require
macOS-only headers (`libkern/OSAtomic.h`, `AvailabilityMacros.h`,
`TargetConditionals.h`) not present on Linux.

Our `config.h` defines only:

- `HAVE_SYNC_BOOL_COMPARE_AND_SWAP_INT 1`
- `HAVE_SYNC_BOOL_COMPARE_AND_SWAP_LONG 1`

`runtime.c` then uses its built-in `__sync_bool_compare_and_swap` wrappers for
`OSAtomicCompareAndSwapInt` / `OSAtomicCompareAndSwapLong`.  No other source
edits were made to `runtime.c` or the headers.

Compile `runtime.c` and `data.c` with host `$(CC)` as C11 host C:
`$(CC) $(CPPFLAGS) -O2 -std=c11 -fPIC -Wall -Wno-unused-function -Wno-unused-but-set-global -MMD -MP -c runtime.c`.
The two `-Wno-*` flags are scoped ONLY to third-party `runtime.c` (it defines a
static `OSAtomicCompareAndSwapLong` wrapper that is unused when 64-bit CAS is
performed via Int CAS or inline, and GC flag globals set but not used without a
GC).  With `-Wall` alone GCC produced zero warnings and Clang emitted only
those `-Wunused-function` / `-Wunused-but-set-global` warnings.  `data.c`
compiles cleanly with plain `-Wall`.  Link both objects into `macho-run`.

## Symbols bound into guests (Mach-O symbol table names)

Verified via `nm` on host `runtime.o`/`data.o` and `llvm-nm -u` on `-fblocks`
Darwin guest objects:

- `__NSConcreteStackBlock` -> `_NSConcreteStackBlock` (array address used as block `isa`)
- `__NSConcreteGlobalBlock` -> `_NSConcreteGlobalBlock`
- `__NSConcreteMallocBlock` -> `_NSConcreteMallocBlock`
- `__Block_copy` -> `&_Block_copy` (`Block_copy(b)` macro expands to `_Block_copy`)
- `__Block_release` -> `&_Block_release`
- `__Block_object_assign` -> `&_Block_object_assign` (used for nested block captures)
- `__Block_object_dispose` -> `&_Block_object_dispose`

## License

Apple 2008-2010 MIT license, preserved in every copied file header and
reproduced in full in `LICENSE.txt`.
