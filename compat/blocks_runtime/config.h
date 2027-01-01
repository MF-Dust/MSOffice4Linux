/*
 * Linux host configuration for compiler-rt BlocksRuntime (D11).
 *
 * runtime.c includes "config.h" directly.  We deliberately do NOT define
 * HAVE_AVAILABILITY_MACROS_H, HAVE_TARGET_CONDITIONALS_H, HAVE_OSATOMIC_* or
 * HAVE_LIBKERN_OSATOMIC_H (those are macOS SDK headers).  Instead we select the
 * compiler __sync atomic compare-and-swap branch, which runtime.c implements
 * itself via OSAtomicCompareAndSwap{Int,Long} wrappers.
 */
#ifndef BLOCKS_RUNTIME_LINUX_CONFIG_H
#define BLOCKS_RUNTIME_LINUX_CONFIG_H

#define HAVE_SYNC_BOOL_COMPARE_AND_SWAP_INT 1
#define HAVE_SYNC_BOOL_COMPARE_AND_SWAP_LONG 1

#endif /* BLOCKS_RUNTIME_LINUX_CONFIG_H */
