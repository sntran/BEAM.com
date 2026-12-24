/* The names that Clang has for wasm32, and that xcc does not have. The
 * compiler reads this file before each C file (scripts/xcc.sh). */
#pragma once

/* The types. With -mlong64 (__WCC_LONG64__), the word long in a file of the
 * user is a type of 64 bits, and here it has 32 bits. */
typedef unsigned long __wcc_size_t;
typedef long __wcc_ptrdiff_t;
#ifdef __WCC_LONG64__
#undef __ILP32__
#undef __SIZEOF_LONG__
#define __SIZEOF_LONG__ 8
typedef unsigned long long __wcc_ulong_t;
#else
typedef unsigned long __wcc_ulong_t;
#endif
#define __CHAR_BIT__ 8
#define __SIZE_TYPE__ __wcc_size_t
#define __PTRDIFF_TYPE__ __wcc_ptrdiff_t
#define __INTPTR_TYPE__ __wcc_ptrdiff_t
#define __UINTPTR_TYPE__ __wcc_size_t
#define __WCHAR_TYPE__ int
#define __WINT_TYPE__ int
#define __INTMAX_TYPE__ long long
#define __UINTMAX_TYPE__ unsigned long long
#define __INT8_TYPE__ signed char
#define __INT16_TYPE__ short
#define __INT32_TYPE__ int
#define __INT64_TYPE__ long long
#define __UINT8_TYPE__ unsigned char
#define __UINT16_TYPE__ unsigned short
#define __UINT32_TYPE__ unsigned int
#define __UINT64_TYPE__ unsigned long long
#define __SCHAR_MAX__ 127
#define __SHRT_MAX__ 32767
#define __INT_MAX__ 2147483647
#ifdef __WCC_LONG64__
#define __LONG_MAX__ 9223372036854775807L
#define __LONG_WIDTH__ 64
#else
#define __LONG_MAX__ 2147483647L
#define __LONG_WIDTH__ 32
#endif
#define __LONG_LONG_MAX__ 9223372036854775807LL
#define __INTMAX_MAX__ 9223372036854775807LL
#define __SIZE_MAX__ 4294967295U
#define __PTRDIFF_MAX__ 2147483647
#define __INTPTR_MAX__ 2147483647
#define __UINTPTR_MAX__ 4294967295U
#define __WCHAR_MAX__ 2147483647
#define __SIZEOF_SHORT__ 2
#define __SIZEOF_FLOAT__ 4
#define __SIZEOF_DOUBLE__ 8
#define __SIZEOF_LONG_DOUBLE__ 8
#define __SIZEOF_PTRDIFF_T__ 4
#define __SIZEOF_WCHAR_T__ 4
#define __SIZEOF_WINT_T__ 4
#define __INT_WIDTH__ 32
#define __LLONG_WIDTH__ 64
#define __POINTER_WIDTH__ 32
#define __BIGGEST_ALIGNMENT__ 16
#define __ORDER_LITTLE_ENDIAN__ 1234
#define __ORDER_BIG_ENDIAN__ 4321
#define __ORDER_PDP_ENDIAN__ 3412
#define __BYTE_ORDER__ __ORDER_LITTLE_ENDIAN__
#define __FLOAT_WORD_ORDER__ __ORDER_LITTLE_ENDIAN__
#define __LITTLE_ENDIAN__ 1

/* The floating-point types: long double is double. */
#define __FLT_RADIX__ 2
#define __FLT_EVAL_METHOD__ 0
#define __DECIMAL_DIG__ 17
#define __FLT_MANT_DIG__ 24
#define __FLT_DIG__ 6
#define __FLT_DECIMAL_DIG__ 9
#define __FLT_MIN_EXP__ (-125)
#define __FLT_MIN_10_EXP__ (-37)
#define __FLT_MAX_EXP__ 128
#define __FLT_MAX_10_EXP__ 38
#define __FLT_MIN__ 1.17549435e-38F
#define __FLT_MAX__ 3.40282347e+38F
#define __FLT_EPSILON__ 1.19209290e-7F
#define __FLT_DENORM_MIN__ 1.40129846e-45F
#define __DBL_MANT_DIG__ 53
#define __DBL_DIG__ 15
#define __DBL_DECIMAL_DIG__ 17
#define __DBL_MIN_EXP__ (-1021)
#define __DBL_MIN_10_EXP__ (-307)
#define __DBL_MAX_EXP__ 1024
#define __DBL_MAX_10_EXP__ 308
#define __DBL_MIN__ 2.2250738585072014e-308
#define __DBL_MAX__ 1.7976931348623157e+308
#define __DBL_EPSILON__ 2.2204460492503131e-16
#define __DBL_DENORM_MIN__ 4.9406564584124654e-324
#define __LDBL_MANT_DIG__ 53
#define __LDBL_DIG__ 15
#define __LDBL_DECIMAL_DIG__ 17
#define __LDBL_MIN_EXP__ (-1021)
#define __LDBL_MIN_10_EXP__ (-307)
#define __LDBL_MAX_EXP__ 1024
#define __LDBL_MAX_10_EXP__ 308
#define __LDBL_MIN__ 2.2250738585072014e-308
#define __LDBL_MAX__ 1.7976931348623157e+308
#define __LDBL_EPSILON__ 2.2204460492503131e-16
#define __LDBL_DENORM_MIN__ 4.9406564584124654e-324

#define __STDC_NO_COMPLEX__ 1
#define __STDC_NO_THREADS__ 1
#define __STDC_NO_VLA__ 1
#define __STDC_HOSTED__ 1
#define __STDC_UTF_16__ 1
#define __STDC_UTF_32__ 1

/* The emulated parts of wasi-libc: libc.a has their functions. */
#define _WASI_EMULATED_SIGNAL 1
#define _WASI_EMULATED_MMAN 1
#define _WASI_EMULATED_PROCESS_CLOCKS 1
#define _WASI_EMULATED_GETPID 1

/* Keywords. One thread: a variable of a thread, or an atomic one, is a
 * variable. */
#define __extension__
#define _Thread_local
#define __thread
#define __builtin_va_arg_pack() 0
#define __has_builtin(x) 0
#define __has_attribute(x) 0
#define __has_feature(x) 0
#define __has_extension(x) 0
#define __has_c_attribute(x) 0
#define __has_cpp_attribute(x) 0
#define __has_declspec_attribute(x) 0

/* Builtin functions. wcc_builtin.c has the ones that are instructions. */
#define __builtin_offsetof(type, member) ((__wcc_size_t)&((type *)0)->member)
#define __builtin_constant_p(x) 0
#define __builtin_choose_expr(cond, a, b) ((cond) ? (a) : (b))
#define __builtin_types_compatible_p(a, b) _Generic(*(a *)0, b: 1, default: 0)
#define __builtin_prefetch(...) ((void)0)
#define __builtin_assume(x) ((void)0)
#define __builtin_assume_aligned(p, ...) ((void *)(p))
#define __builtin_expect_with_probability(x, y, z) __builtin_expect(x, y)
#define __builtin_object_size(p, type) ((type) & 2 ? (__wcc_size_t)0 : ~(__wcc_size_t)0)
#define __builtin_dynamic_object_size(p, type) __builtin_object_size(p, type)
#define __builtin_return_address(n) ((void *)0)
#define __builtin_frame_address(n) ((void *)0)
#define __builtin_alloca(n) alloca(n)
#define __builtin_wasm_memory_copy(d, s, to, from, n) __wcc_memory_copy(to, from, n)
#define __builtin_wasm_memory_fill(d, to, c, n) __wcc_memory_fill(to, c, n)

#define __builtin_huge_val() 1e999
#define __builtin_huge_valf() 1e999f
#define __builtin_huge_vall() 1e999L
#define __builtin_inf() 1e999
#define __builtin_inff() 1e999f
#define __builtin_infl() 1e999L
#define __builtin_nanf(s) ((float)__builtin_nan(s))
#define __builtin_nanl(s) __builtin_nan(s)

#define __builtin_isnan(x) __wcc_isnan(x)
#define __builtin_isinf(x) __wcc_isinf(x)
#define __builtin_isinf_sign(x) __wcc_isinf(x)
#define __builtin_isfinite(x) __wcc_isfinite(x)
#define __builtin_isnormal(x) (sizeof(x) == sizeof(float) ? __wcc_isnormalf(x) : __wcc_isnormal(x))
#define __builtin_signbit(x) __wcc_signbit(x)
#define __builtin_signbitf(x) __wcc_signbit(x)
#define __builtin_signbitl(x) __wcc_signbit(x)
#define __builtin_fpclassify(nan, inf, normal, subnormal, zero, x) \
    (__wcc_isnan(x) ? (nan) : __wcc_isinf(x) ? (inf) : (x) == 0 ? (zero) \
     : __builtin_isnormal(x) ? (normal) : (subnormal))
#define __builtin_isgreater(x, y) ((x) > (y))
#define __builtin_isgreaterequal(x, y) ((x) >= (y))
#define __builtin_isless(x, y) ((x) < (y))
#define __builtin_islessequal(x, y) ((x) <= (y))
#define __builtin_islessgreater(x, y) __wcc_islessgreater(x, y)
#define __builtin_isunordered(x, y) (__wcc_isnan(x) || __wcc_isnan(y))

static inline int __wcc_isnan(double x) { return x != x; }
static inline int __wcc_isinf(double x) { return x == 1e999 ? 1 : x == -1e999 ? -1 : 0; }
static inline int __wcc_isfinite(double x) { return x - x == 0; }
static inline int __wcc_isnormal(double x) {
    double a = __builtin_fabs(x);
    return a >= __DBL_MIN__ && a <= __DBL_MAX__;
}
static inline int __wcc_isnormalf(double x) {
    double a = __builtin_fabs(x);
    return a >= __FLT_MIN__ && a <= __FLT_MAX__;
}
static inline int __wcc_signbit(double x) { return __builtin_copysign(1.0, x) < 0; }
static inline int __wcc_islessgreater(double x, double y) { return x < y || x > y; }

static inline unsigned short __builtin_bswap16(unsigned short x) { return (unsigned short)(x << 8 | x >> 8); }
static inline unsigned int __builtin_bswap32(unsigned int x) {
    return x << 24 | (x & 0xff00) << 8 | (x >> 8 & 0xff00) | x >> 24;
}
static inline unsigned long long __builtin_bswap64(unsigned long long x) {
    return (unsigned long long)__builtin_bswap32((unsigned int)x) << 32 | __builtin_bswap32((unsigned int)(x >> 32));
}
static inline int __builtin_ffs(int x) { return x ? __builtin_ctz(x) + 1 : 0; }
static inline int __builtin_ffsl(long x) { return x ? __builtin_ctz((unsigned)x) + 1 : 0; }
static inline int __builtin_ffsll(long long x) { return x ? (int)__builtin_ctzll(x) + 1 : 0; }
static inline int __builtin_parity(unsigned x) { return __builtin_popcount(x) & 1; }
static inline int __builtin_parityl(unsigned long x) { return __builtin_popcountl(x) & 1; }
static inline int __builtin_parityll(unsigned long long x) { return (int)__builtin_popcountll(x) & 1; }
static inline int __builtin_clrsb(int x) { return x ^ x >> 31 ? __builtin_clz(x ^ x >> 31) - 1 : 31; }
static inline int __builtin_clrsbll(long long x) { return x ^ x >> 63 ? (int)__builtin_clzll(x ^ x >> 63) - 1 : 63; }
static inline unsigned char __builtin_rotateleft8(unsigned char x, unsigned char n) { return (unsigned char)(x << (n & 7) | x >> (-n & 7)); }
static inline unsigned short __builtin_rotateleft16(unsigned short x, unsigned short n) { return (unsigned short)(x << (n & 15) | x >> (-n & 15)); }
static inline unsigned int __builtin_rotateleft32(unsigned int x, unsigned int n) { return x << (n & 31) | x >> (-n & 31); }
static inline unsigned long long __builtin_rotateleft64(unsigned long long x, unsigned long long n) { return x << (n & 63) | x >> (-n & 63); }
#define __builtin_rotateright8(x, n) __builtin_rotateleft8(x, -(n))
#define __builtin_rotateright16(x, n) __builtin_rotateleft16(x, -(n))
#define __builtin_rotateright32(x, n) __builtin_rotateleft32(x, -(n))
#define __builtin_rotateright64(x, n) __builtin_rotateleft64(x, -(n))
#ifdef __WCC_LONG64__
#define __builtin_labs(x) __wcc_llabs(x)
#define __builtin_ffsl(x) __builtin_ffsll(x)
#define __builtin_parityl(x) __builtin_parityll(x)
#else
#define __builtin_labs(x) __wcc_abs(x)
#endif

/* The C library has these functions. A program can use them with no header. */
#define __WCC_LIBC(proto, call) ({ extern proto; call; })
#define __builtin_abort abort
#define __builtin_exit(...) __WCC_LIBC(void exit(int), exit(__VA_ARGS__))
#define __builtin_malloc(...) __WCC_LIBC(void *malloc(__wcc_size_t), malloc(__VA_ARGS__))
#define __builtin_calloc(...) __WCC_LIBC(void *calloc(__wcc_size_t, __wcc_size_t), calloc(__VA_ARGS__))
#define __builtin_realloc(...) __WCC_LIBC(void *realloc(void *, __wcc_size_t), realloc(__VA_ARGS__))
#define __builtin_free(...) __WCC_LIBC(void free(void *), free(__VA_ARGS__))
#define __builtin_memcpy memcpy
#define __builtin_memmove memmove
#define __builtin_memset memset
#define __builtin_memcmp memcmp
#define __builtin_memchr(...) __WCC_LIBC(void *memchr(const void *, int, __wcc_size_t), memchr(__VA_ARGS__))
#define __builtin_strlen strlen
#define __builtin_strcpy(...) __WCC_LIBC(char *strcpy(char *, const char *), strcpy(__VA_ARGS__))
#define __builtin_strncpy(...) __WCC_LIBC(char *strncpy(char *, const char *, __wcc_size_t), strncpy(__VA_ARGS__))
#define __builtin_strcat(...) __WCC_LIBC(char *strcat(char *, const char *), strcat(__VA_ARGS__))
#define __builtin_strcmp(...) __WCC_LIBC(int strcmp(const char *, const char *), strcmp(__VA_ARGS__))
#define __builtin_strncmp(...) __WCC_LIBC(int strncmp(const char *, const char *, __wcc_size_t), strncmp(__VA_ARGS__))
#define __builtin_strchr(...) __WCC_LIBC(char *strchr(const char *, int), strchr(__VA_ARGS__))
#define __builtin_strrchr(...) __WCC_LIBC(char *strrchr(const char *, int), strrchr(__VA_ARGS__))
#define __builtin_strstr(...) __WCC_LIBC(char *strstr(const char *, const char *), strstr(__VA_ARGS__))
#define __builtin_printf(...) __WCC_LIBC(int printf(const char *, ...), printf(__VA_ARGS__))
#define __builtin_sprintf(...) __WCC_LIBC(int sprintf(char *, const char *, ...), sprintf(__VA_ARGS__))
#define __builtin_snprintf(...) __WCC_LIBC(int snprintf(char *, __wcc_size_t, const char *, ...), snprintf(__VA_ARGS__))
#define __builtin_puts(...) __WCC_LIBC(int puts(const char *), puts(__VA_ARGS__))
#define __builtin_putchar(...) __WCC_LIBC(int putchar(int), putchar(__VA_ARGS__))
#define __builtin_abs(x) __wcc_abs(x)
#define __builtin_llabs(x) __wcc_llabs(x)
#define __builtin_fmin(...) __WCC_LIBC(double fmin(double, double), fmin(__VA_ARGS__))
#define __builtin_fmax(...) __WCC_LIBC(double fmax(double, double), fmax(__VA_ARGS__))
#define __builtin_fma(...) __WCC_LIBC(double fma(double, double, double), fma(__VA_ARGS__))
#define __builtin_pow(...) __WCC_LIBC(double pow(double, double), pow(__VA_ARGS__))
#define __builtin_exp(...) __WCC_LIBC(double exp(double), exp(__VA_ARGS__))
#define __builtin_log(...) __WCC_LIBC(double log(double), log(__VA_ARGS__))
#define __builtin_sin(...) __WCC_LIBC(double sin(double), sin(__VA_ARGS__))
#define __builtin_cos(...) __WCC_LIBC(double cos(double), cos(__VA_ARGS__))
static inline int __wcc_abs(int x) { return x < 0 ? -x : x; }
static inline long long __wcc_llabs(long long x) { return x < 0 ? -x : x; }
/* The type of a size, not of a `long' in the source: wcc has a warning for
   a value of 64 bits in a `long'. */
#define __WCC_SIZE __typeof__(sizeof(int))
extern void *memcpy(void *, const void *, __WCC_SIZE);
extern void *memmove(void *, const void *, __WCC_SIZE);
extern void *memset(void *, int, __WCC_SIZE);
extern int memcmp(const void *, const void *, __WCC_SIZE);
extern __WCC_SIZE strlen(const char *);
extern _Noreturn void abort(void);

/* The arithmetic with a check: the result has the type of *(p). */
#define __WCC_U64(p) (sizeof(*(p)) == 8 && (__typeof__(*(p)))-1 > 0)
#define __WCC_CHECKED(op, a, b, p) \
    ({ long long __wcc_r; int __wcc_o = __WCC_U64(p) ? __wcc_u##op(a, b, &__wcc_r) : __wcc_s##op(a, b, &__wcc_r); \
       *(p) = (__typeof__(*(p)))__wcc_r; __wcc_o || (!__WCC_U64(p) && (long long)(__typeof__(*(p)))__wcc_r != __wcc_r); })
#define __builtin_add_overflow(a, b, p) __WCC_CHECKED(add, a, b, p)
#define __builtin_sub_overflow(a, b, p) __WCC_CHECKED(sub, a, b, p)
#define __builtin_mul_overflow(a, b, p) __WCC_CHECKED(mul, a, b, p)
#define __builtin_sadd_overflow __builtin_add_overflow
#define __builtin_saddl_overflow __builtin_add_overflow
#define __builtin_saddll_overflow __builtin_add_overflow
#define __builtin_uadd_overflow __builtin_add_overflow
#define __builtin_uaddl_overflow __builtin_add_overflow
#define __builtin_uaddll_overflow __builtin_add_overflow
#define __builtin_ssub_overflow __builtin_sub_overflow
#define __builtin_ssubl_overflow __builtin_sub_overflow
#define __builtin_ssubll_overflow __builtin_sub_overflow
#define __builtin_usub_overflow __builtin_sub_overflow
#define __builtin_usubl_overflow __builtin_sub_overflow
#define __builtin_usubll_overflow __builtin_sub_overflow
#define __builtin_smul_overflow __builtin_mul_overflow
#define __builtin_smull_overflow __builtin_mul_overflow
#define __builtin_smulll_overflow __builtin_mul_overflow
#define __builtin_umul_overflow __builtin_mul_overflow
#define __builtin_umull_overflow __builtin_mul_overflow
#define __builtin_umulll_overflow __builtin_mul_overflow
static inline int __wcc_uadd(unsigned long long a, unsigned long long b, long long *r) {
    unsigned long long s = a + b;
    *r = (long long)s;
    return s < a;
}
static inline int __wcc_usub(unsigned long long a, unsigned long long b, long long *r) {
    *r = (long long)(a - b);
    return a < b;
}
static inline int __wcc_umul(unsigned long long a, unsigned long long b, long long *r) {
    unsigned long long m = a * b;
    *r = (long long)m;
    return a != 0 && m / a != b;
}
static inline int __wcc_sadd(long long a, long long b, long long *r) {
    unsigned long long s = (unsigned long long)a + (unsigned long long)b;
    *r = (long long)s;
    return (long long)((s ^ a) & (s ^ b)) < 0;
}
static inline int __wcc_ssub(long long a, long long b, long long *r) {
    unsigned long long s = (unsigned long long)a - (unsigned long long)b;
    *r = (long long)s;
    return (long long)((a ^ b) & (a ^ s)) < 0;
}
static inline int __wcc_smul(long long a, long long b, long long *r) {
    unsigned long long x = a < 0 ? 0ULL - a : a, y = b < 0 ? 0ULL - b : b, m = x * y;
    int negative = (a < 0) != (b < 0);
    *r = (long long)(negative ? 0ULL - m : m);
    return (x != 0 && m / x != y) || m > 9223372036854775807ULL + negative;
}

/* The atomic functions of GCC: one thread, so an operation is atomic. */
#define __ATOMIC_RELAXED 0
#define __ATOMIC_CONSUME 1
#define __ATOMIC_ACQUIRE 2
#define __ATOMIC_RELEASE 3
#define __ATOMIC_ACQ_REL 4
#define __ATOMIC_SEQ_CST 5
#define __GCC_ATOMIC_BOOL_LOCK_FREE 2
#define __GCC_ATOMIC_CHAR_LOCK_FREE 2
#define __GCC_ATOMIC_SHORT_LOCK_FREE 2
#define __GCC_ATOMIC_INT_LOCK_FREE 2
#define __GCC_ATOMIC_LONG_LOCK_FREE 2
#define __GCC_ATOMIC_LLONG_LOCK_FREE 2
#define __GCC_ATOMIC_POINTER_LOCK_FREE 2
#define __WCC_FETCH(p, op, v) \
    ({ __typeof__(p) __wcc_p = (p); __typeof__(*(p) op (v)) __wcc_old = *__wcc_p; *__wcc_p = __wcc_old op (v); __wcc_old; })
#define __WCC_FETCH_NAND(p, v) \
    ({ __typeof__(p) __wcc_p = (p); __typeof__(*(p) & (v)) __wcc_old = *__wcc_p; *__wcc_p = ~(__wcc_old & (v)); __wcc_old; })
#define __WCC_SWAP(p, v) \
    ({ __typeof__(p) __wcc_p = (p); __typeof__(1 ? *(p) : (v)) __wcc_old = *__wcc_p; *__wcc_p = (v); __wcc_old; })
#define __WCC_CAS(p, old, new, value) \
    ({ __typeof__(p) __wcc_p = (p); __typeof__(1 ? *(p) : (old)) __wcc_old = *__wcc_p, __wcc_want = (old); \
       int __wcc_same = __wcc_old == __wcc_want; if (__wcc_same) *__wcc_p = (new); value; })
#define __WCC_CAS_N(p, e, v) \
    ({ __typeof__(p) __wcc_p = (p); __typeof__(e) __wcc_e = (e); int __wcc_same = *__wcc_p == *__wcc_e; \
       if (__wcc_same) *__wcc_p = (v); else *__wcc_e = *__wcc_p; __wcc_same; })
#define __sync_synchronize() ((void)0)
#define __sync_fetch_and_add(p, v, ...) __WCC_FETCH(p, +, v)
#define __sync_fetch_and_sub(p, v, ...) __WCC_FETCH(p, -, v)
#define __sync_fetch_and_or(p, v, ...) __WCC_FETCH(p, |, v)
#define __sync_fetch_and_and(p, v, ...) __WCC_FETCH(p, &, v)
#define __sync_fetch_and_xor(p, v, ...) __WCC_FETCH(p, ^, v)
#define __sync_fetch_and_nand(p, v, ...) __WCC_FETCH_NAND(p, v)
#define __sync_add_and_fetch(p, v, ...) (*(p) += (v))
#define __sync_sub_and_fetch(p, v, ...) (*(p) -= (v))
#define __sync_or_and_fetch(p, v, ...) (*(p) |= (v))
#define __sync_and_and_fetch(p, v, ...) (*(p) &= (v))
#define __sync_xor_and_fetch(p, v, ...) (*(p) ^= (v))
#define __sync_bool_compare_and_swap(p, o, n, ...) __WCC_CAS(p, o, n, __wcc_same)
#define __sync_val_compare_and_swap(p, o, n, ...) __WCC_CAS(p, o, n, __wcc_old)
#define __sync_lock_test_and_set(p, v, ...) __WCC_SWAP(p, v)
#define __sync_lock_release(p, ...) ((void)(*(p) = 0))
#define __atomic_thread_fence(m) ((void)0)
#define __atomic_signal_fence(m) ((void)0)
#define __atomic_always_lock_free(n, p) ((n) <= 8)
#define __atomic_is_lock_free(n, p) ((n) <= 8)
#define __atomic_load_n(p, m) (*(p))
#define __atomic_load(p, r, m) ((void)(*(r) = *(p)))
#define __atomic_store_n(p, v, m) ((void)(*(p) = (v)))
#define __atomic_store(p, v, m) ((void)(*(p) = *(v)))
#define __atomic_exchange_n(p, v, m) __WCC_SWAP(p, v)
#define __atomic_exchange(p, v, r, m) ((void)(*(r) = __WCC_SWAP(p, *(v))))
#define __atomic_compare_exchange_n(p, e, v, w, s, f) __WCC_CAS_N(p, e, v)
#define __atomic_compare_exchange(p, e, v, w, s, f) __WCC_CAS_N(p, e, *(v))
#define __atomic_fetch_add(p, v, m) __WCC_FETCH(p, +, v)
#define __atomic_fetch_sub(p, v, m) __WCC_FETCH(p, -, v)
#define __atomic_fetch_or(p, v, m) __WCC_FETCH(p, |, v)
#define __atomic_fetch_and(p, v, m) __WCC_FETCH(p, &, v)
#define __atomic_fetch_xor(p, v, m) __WCC_FETCH(p, ^, v)
#define __atomic_fetch_nand(p, v, m) __WCC_FETCH_NAND(p, v)
#define __atomic_add_fetch(p, v, m) (*(p) += (v))
#define __atomic_sub_fetch(p, v, m) (*(p) -= (v))
#define __atomic_or_fetch(p, v, m) (*(p) |= (v))
#define __atomic_and_fetch(p, v, m) (*(p) &= (v))
#define __atomic_xor_fetch(p, v, m) (*(p) ^= (v))
#define __atomic_test_and_set(p, m) ((_Bool)__WCC_SWAP((unsigned char *)(p), 1))
#define __atomic_clear(p, m) ((void)(*(unsigned char *)(p) = 0))
