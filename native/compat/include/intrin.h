/* compat shim for <intrin.h>.
 * With -fms-extensions clang already provides the MSVC intrinsics as builtins (_Interlocked*,
 * _BitScanForward, _byteswap_*, ...) with MSVC's 32-bit `long` mapped to int on LP64, so only
 * what is missing on arm64 is defined here. NOTE: casts like `(volatile long*)&uint32Var` that
 * MSVC code used to feed these builtins are 64-bit bugs on LP64 and are patched at the call site. */
#pragma once
#include "../ltcompat.h"

#define _ReturnAddress()          __builtin_return_address(0)
#define _AddressOfReturnAddress() __builtin_frame_address(0)

#if defined(__aarch64__)
static inline unsigned long long __rdtsc(void)
{
    unsigned long long v;
    __asm__ __volatile__("mrs %0, cntvct_el0" : "=r"(v));
    return v;
}
#endif
