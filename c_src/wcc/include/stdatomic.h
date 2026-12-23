/* stdatomic.h of C11 for one thread (wcc_predef.h). */
#pragma once
#include <stddef.h>
#include <stdint.h>

typedef enum {
    memory_order_relaxed = __ATOMIC_RELAXED,
    memory_order_consume = __ATOMIC_CONSUME,
    memory_order_acquire = __ATOMIC_ACQUIRE,
    memory_order_release = __ATOMIC_RELEASE,
    memory_order_acq_rel = __ATOMIC_ACQ_REL,
    memory_order_seq_cst = __ATOMIC_SEQ_CST
} memory_order;

typedef _Bool atomic_bool;
typedef char atomic_char;
typedef signed char atomic_schar;
typedef unsigned char atomic_uchar;
typedef short atomic_short;
typedef unsigned short atomic_ushort;
typedef int atomic_int;
typedef unsigned int atomic_uint;
#ifdef __WCC_LONG64__
typedef long long atomic_long;
typedef unsigned long long atomic_ulong;
#else
typedef long atomic_long;
typedef unsigned long atomic_ulong;
#endif
typedef long long atomic_llong;
typedef unsigned long long atomic_ullong;
typedef int_least8_t atomic_int_least8_t;
typedef uint_least8_t atomic_uint_least8_t;
typedef int_least16_t atomic_int_least16_t;
typedef uint_least16_t atomic_uint_least16_t;
typedef int_least32_t atomic_int_least32_t;
typedef uint_least32_t atomic_uint_least32_t;
typedef int_least64_t atomic_int_least64_t;
typedef uint_least64_t atomic_uint_least64_t;
typedef int_fast8_t atomic_int_fast8_t;
typedef uint_fast8_t atomic_uint_fast8_t;
typedef int_fast16_t atomic_int_fast16_t;
typedef uint_fast16_t atomic_uint_fast16_t;
typedef int_fast32_t atomic_int_fast32_t;
typedef uint_fast32_t atomic_uint_fast32_t;
typedef int_fast64_t atomic_int_fast64_t;
typedef uint_fast64_t atomic_uint_fast64_t;
typedef intptr_t atomic_intptr_t;
typedef uintptr_t atomic_uintptr_t;
typedef size_t atomic_size_t;
typedef ptrdiff_t atomic_ptrdiff_t;
typedef intmax_t atomic_intmax_t;
typedef uintmax_t atomic_uintmax_t;
typedef struct { _Bool _Value; } atomic_flag;

#define ATOMIC_BOOL_LOCK_FREE 2
#define ATOMIC_CHAR_LOCK_FREE 2
#define ATOMIC_SHORT_LOCK_FREE 2
#define ATOMIC_INT_LOCK_FREE 2
#define ATOMIC_LONG_LOCK_FREE 2
#define ATOMIC_LLONG_LOCK_FREE 2
#define ATOMIC_POINTER_LOCK_FREE 2
#define ATOMIC_FLAG_INIT {0}
#define ATOMIC_VAR_INIT(v) (v)
#define kill_dependency(x) (x)

#define atomic_init(p, v) ((void)(*(p) = (v)))
#define atomic_is_lock_free(p) (sizeof(*(p)) <= 8)
#define atomic_thread_fence(m) ((void)0)
#define atomic_signal_fence(m) ((void)0)
#define atomic_load(p) (*(p))
#define atomic_load_explicit(p, m) (*(p))
#define atomic_store(p, v) ((void)(*(p) = (v)))
#define atomic_store_explicit(p, v, m) ((void)(*(p) = (v)))
#define atomic_exchange(p, v) __WCC_SWAP(p, v)
#define atomic_exchange_explicit(p, v, m) __WCC_SWAP(p, v)
#define atomic_compare_exchange_strong(p, e, v) __WCC_CAS_N(p, e, v)
#define atomic_compare_exchange_strong_explicit(p, e, v, s, f) __WCC_CAS_N(p, e, v)
#define atomic_compare_exchange_weak(p, e, v) __WCC_CAS_N(p, e, v)
#define atomic_compare_exchange_weak_explicit(p, e, v, s, f) __WCC_CAS_N(p, e, v)
#define atomic_fetch_add(p, v) __WCC_FETCH(p, +, v)
#define atomic_fetch_add_explicit(p, v, m) __WCC_FETCH(p, +, v)
#define atomic_fetch_sub(p, v) __WCC_FETCH(p, -, v)
#define atomic_fetch_sub_explicit(p, v, m) __WCC_FETCH(p, -, v)
#define atomic_fetch_or(p, v) __WCC_FETCH(p, |, v)
#define atomic_fetch_or_explicit(p, v, m) __WCC_FETCH(p, |, v)
#define atomic_fetch_and(p, v) __WCC_FETCH(p, &, v)
#define atomic_fetch_and_explicit(p, v, m) __WCC_FETCH(p, &, v)
#define atomic_fetch_xor(p, v) __WCC_FETCH(p, ^, v)
#define atomic_fetch_xor_explicit(p, v, m) __WCC_FETCH(p, ^, v)
#define atomic_flag_test_and_set(p) __WCC_SWAP(&(p)->_Value, 1)
#define atomic_flag_test_and_set_explicit(p, m) __WCC_SWAP(&(p)->_Value, 1)
#define atomic_flag_clear(p) ((void)((p)->_Value = 0))
#define atomic_flag_clear_explicit(p, m) ((void)((p)->_Value = 0))
