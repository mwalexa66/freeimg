/*
 * Cross-compiler C99/MSVC stdatomic.h compatibility layer for vendored dav1d.
 * Supports GCC/Clang (__atomic_* builtins) and MSVC Win32/x64 (<intrin.h>).
 */
#ifndef FREEIMG_DAV1D_STDATOMIC_H
#define FREEIMG_DAV1D_STDATOMIC_H

#if !defined(__cplusplus)

#include <stdint.h>
#include <stddef.h>

#if defined(_MSC_VER) && !defined(__clang__)

#include <intrin.h>

typedef volatile int       atomic_int;
typedef volatile unsigned  atomic_uint;
typedef volatile uintptr_t atomic_uintptr_t;

typedef enum memory_order {
    memory_order_relaxed = 0,
    memory_order_consume = 1,
    memory_order_acquire = 2,
    memory_order_release = 3,
    memory_order_acq_rel = 4,
    memory_order_seq_cst = 5
} memory_order;

static __forceinline void fi_atomic_store_sz(volatile void *p, uintptr_t v, size_t sz) {
    if (sz == 4) {
        _InterlockedExchange((volatile long *)p, (long)v);
    }
#ifdef _WIN64
    else {
        _InterlockedExchange64((volatile __int64 *)p, (__int64)v);
    }
#endif
}

static __forceinline uintptr_t fi_atomic_load_sz(const volatile void *p, size_t sz) {
    uintptr_t v;
    if (sz == 4) {
        v = (uintptr_t)(unsigned long)_InterlockedOr((volatile long *)p, 0);
    }
#ifdef _WIN64
    else {
        v = (uintptr_t)_InterlockedOr64((volatile __int64 *)p, 0);
    }
#endif
    return v;
}

static __forceinline uintptr_t fi_atomic_xchg_sz(volatile void *p, uintptr_t v, size_t sz) {
    if (sz == 4) {
        return (uintptr_t)(unsigned long)_InterlockedExchange((volatile long *)p, (long)v);
    }
#ifdef _WIN64
    return (uintptr_t)_InterlockedExchange64((volatile __int64 *)p, (__int64)v);
#else
    return 0;
#endif
}

static __forceinline uintptr_t fi_atomic_add_sz(volatile void *p, intptr_t inc, size_t sz) {
    if (sz == 4) {
        return (uintptr_t)(unsigned long)_InterlockedExchangeAdd((volatile long *)p, (long)inc);
    }
#ifdef _WIN64
    return (uintptr_t)_InterlockedExchangeAdd64((volatile __int64 *)p, (__int64)inc);
#else
    return 0;
#endif
}

static __forceinline uintptr_t fi_atomic_or_sz(volatile void *p, uintptr_t val, size_t sz) {
    if (sz == 4) {
        return (uintptr_t)(unsigned long)_InterlockedOr((volatile long *)p, (long)val);
    }
#ifdef _WIN64
    return (uintptr_t)_InterlockedOr64((volatile __int64 *)p, (__int64)val);
#else
    return 0;
#endif
}

static __forceinline int fi_atomic_cas_sz(volatile void *p, void *expected, uintptr_t desired, size_t sz) {
    if (sz == 4) {
        long exp = *(long *)expected;
        long old = _InterlockedCompareExchange((volatile long *)p, (long)desired, exp);
        if (old == exp) return 1;
        *(long *)expected = old;
        return 0;
    }
#ifdef _WIN64
    else {
        __int64 exp = *(__int64 *)expected;
        __int64 old = _InterlockedCompareExchange64((volatile __int64 *)p, (__int64)desired, exp);
        if (old == exp) return 1;
        *(__int64 *)expected = old;
        return 0;
    }
#else
    return 0;
#endif
}

#define atomic_init(p_a, v)                        do { *(p_a) = (v); } while (0)
#define atomic_store(p_a, v)                       fi_atomic_store_sz((volatile void *)(p_a), (uintptr_t)(v), sizeof(*(p_a)))
#define atomic_store_explicit(p_a, v, mo)          fi_atomic_store_sz((volatile void *)(p_a), (uintptr_t)(v), sizeof(*(p_a)))
#define atomic_load(p_a)                           fi_atomic_load_sz((const volatile void *)(p_a), sizeof(*(p_a)))
#define atomic_load_explicit(p_a, mo)              fi_atomic_load_sz((const volatile void *)(p_a), sizeof(*(p_a)))
#define atomic_fetch_add(p_a, inc)                 fi_atomic_add_sz((volatile void *)(p_a), (intptr_t)(inc), sizeof(*(p_a)))
#define atomic_fetch_add_explicit(p_a, inc, mo)    fi_atomic_add_sz((volatile void *)(p_a), (intptr_t)(inc), sizeof(*(p_a)))
#define atomic_fetch_sub(p_a, dec)                 fi_atomic_add_sz((volatile void *)(p_a), -(intptr_t)(dec), sizeof(*(p_a)))
#define atomic_fetch_sub_explicit(p_a, dec, mo)    fi_atomic_add_sz((volatile void *)(p_a), -(intptr_t)(dec), sizeof(*(p_a)))
#define atomic_exchange(p_a, v)                    fi_atomic_xchg_sz((volatile void *)(p_a), (uintptr_t)(v), sizeof(*(p_a)))
#define atomic_exchange_explicit(p_a, v, mo)       fi_atomic_xchg_sz((volatile void *)(p_a), (uintptr_t)(v), sizeof(*(p_a)))
#define atomic_fetch_or(p_a, v)                    fi_atomic_or_sz((volatile void *)(p_a), (uintptr_t)(v), sizeof(*(p_a)))
#define atomic_fetch_or_explicit(p_a, v, mo)       fi_atomic_or_sz((volatile void *)(p_a), (uintptr_t)(v), sizeof(*(p_a)))
#define atomic_compare_exchange_strong(p_a, e, d)  fi_atomic_cas_sz((volatile void *)(p_a), (void *)(e), (uintptr_t)(d), sizeof(*(p_a)))
#define atomic_compare_exchange_strong_explicit(p_a, e, d, ms, mf) fi_atomic_cas_sz((volatile void *)(p_a), (void *)(e), (uintptr_t)(d), sizeof(*(p_a)))
#define atomic_compare_exchange_weak_explicit(p_a, e, d, ms, mf)   fi_atomic_cas_sz((volatile void *)(p_a), (void *)(e), (uintptr_t)(d), sizeof(*(p_a)))

#else /* GCC / Clang */

typedef int       atomic_int;
typedef unsigned  atomic_uint;
typedef uintptr_t atomic_uintptr_t;

#define memory_order_relaxed __ATOMIC_RELAXED
#define memory_order_acquire __ATOMIC_ACQUIRE
#define memory_order_release __ATOMIC_RELEASE
#define memory_order_acq_rel __ATOMIC_ACQ_REL
#define memory_order_seq_cst __ATOMIC_SEQ_CST

#define atomic_init(p_a, v)                        do { *(p_a) = (v); } while (0)
#define atomic_store(p_a, v)                       __atomic_store_n((p_a), (v), __ATOMIC_SEQ_CST)
#define atomic_store_explicit(p_a, v, mo)          __atomic_store_n((p_a), (v), (mo))
#define atomic_load(p_a)                           __atomic_load_n((p_a), __ATOMIC_SEQ_CST)
#define atomic_load_explicit(p_a, mo)              __atomic_load_n((p_a), (mo))
#define atomic_fetch_add(p_a, inc)                 __atomic_fetch_add((p_a), (inc), __ATOMIC_SEQ_CST)
#define atomic_fetch_add_explicit(p_a, inc, mo)    __atomic_fetch_add((p_a), (inc), (mo))
#define atomic_fetch_sub(p_a, dec)                 __atomic_fetch_sub((p_a), (dec), __ATOMIC_SEQ_CST)
#define atomic_fetch_sub_explicit(p_a, dec, mo)    __atomic_fetch_sub((p_a), (dec), (mo))
#define atomic_exchange(p_a, v)                    __atomic_exchange_n((p_a), (v), __ATOMIC_SEQ_CST)
#define atomic_exchange_explicit(p_a, v, mo)       __atomic_exchange_n((p_a), (v), (mo))
#define atomic_fetch_or(p_a, v)                    __atomic_fetch_or((p_a), (v), __ATOMIC_SEQ_CST)
#define atomic_fetch_or_explicit(p_a, v, mo)       __atomic_fetch_or((p_a), (v), (mo))
#define atomic_compare_exchange_strong(p_a, e, d)  __atomic_compare_exchange_n((p_a), (e), (d), 0, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST)
#define atomic_compare_exchange_strong_explicit(p_a, e, d, ms, mf) __atomic_compare_exchange_n((p_a), (e), (d), 0, (ms), (mf))
#define atomic_compare_exchange_weak_explicit(p_a, e, d, ms, mf)   __atomic_compare_exchange_n((p_a), (e), (d), 1, (ms), (mf))

#endif /* _MSC_VER */

#endif /* !__cplusplus */

#endif /* FREEIMG_DAV1D_STDATOMIC_H */
