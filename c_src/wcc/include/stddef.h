/* stddef.h for wasm32 (scripts/xcc.sh). musl includes it for one type too. */
#ifndef __WCC_STDDEF_H
#define __WCC_STDDEF_H
typedef unsigned long size_t;
typedef long ptrdiff_t;
typedef int wchar_t;
typedef int wint_t;
typedef struct { long long a; long double b; } max_align_t;
#undef NULL
#define NULL ((void *)0)
#define offsetof(type, member) __builtin_offsetof(type, member)
#endif
