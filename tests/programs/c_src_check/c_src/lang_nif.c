/* The C language, for the two compilers of beam.com: TinyCC makes the
 * libraries of the CPUs, and wcc the one of the edge. lang_nif:run(Group)
 * gives a number for the values of a group of functions, and
 * c_src_check.erl has the numbers of GCC. No value depends on the size of a
 * long or of a pointer, or on an order that C does not give. */
#include <erl_nif.h>
#include <limits.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef unsigned char u8;
typedef signed char s8;
typedef unsigned short u16;

/* FNV-1a of the values. */
static __thread uint32_t hash;
static void out(int v)
{
    int i;
    for (i = 0; i < 4; i++)
        hash = (hash ^ ((uint32_t)v >> 8 * i & 0xff)) * 16777619u;
}
static void text(const char *s)
{
    while (*s)
        out(*s++);
}

/* goto and switch: WebAssembly has no jump to a label. */
static int back(int n) { int s = 0; again: s += n; if (--n > 0) goto again; return s; }
static int into_loop(int n)
{
    int i = 0, s = 0;
    if (n > 5)
        goto mid;
    for (i = 0; i < n; ++i) {
        s += 10;
    mid:
        s += i;
        if (s > 1000)
            break;
        if (i == 3)
            continue;
        s++;
    }
    return s;
}
static int into_if(int n)
{
    int s = 0;
    if (n == 1)
        goto in;
    if (n & 2) {
        s += 100;
    in:
        s += 7;
    } else {
        s += 3;
        if (n == 4)
            goto in;
    }
    return s;
}
static int duff(int n)
{
    int c = 0, k = (n + 7) / 8;
    switch (n % 8) {
    case 0: do { c++;
    case 7: c++;
    case 6: c++;
    case 5: c++;
    case 4: c++;
    case 3: c++;
    case 2: c++;
    case 1: c++;
            } while (--k > 0);
    }
    return c;
}
static int state(const char *p)
{
    int n = 0;
start:
    switch (*p) {
    case 0: goto done;
    case 'a': p++; n += 1; goto start;
    case 'b': p++; n += 10; goto b;
    case 'c' ... 'e': p++; n += 1000; goto start;
    default: p++; goto start;
    }
b:
    if (*p == 'b') {
        p++;
        n += 100;
        goto b;
    }
    goto start;
done:
    return n;
}
static int nest(int n)
{
    int i, j, s = 0;
    for (i = 0; i < n; i++) {
        for (j = 0; j < n; j++) {
            if (j == 2)
                goto next;
            if (i * j == 6)
                goto end;
            s += i * j + 1;
        }
    next:;
    retry:
        s++;
        if (s % 7 == 3)
            goto retry;
    }
end:
    return s;
}
/* The code after a loop that a "break" or a "continue" ends. */
#define STOP_IF(c) do { if (!(c)) break; abort(); } while (0)
struct three { int a, b, c; };
static struct three stop(int n) { struct three t = {n, 2, 3}; STOP_IF(n < 0); t.b += n; return t; }
static int leave(int n) { do { if (n > 3) break; return 1; } while (0); return 2; }
static int go_on(int n) { do { if (n > 3) continue; return 1; } while (n++ < 6); return n; }
static int inner(int n)
{
    do {
        switch (n) { case 1: break; case 2: return 5; default: continue; }
        n = 9;
        break;
    } while (0);
    return n;
}
static int twice(int n)
{
    do {
        do { if (n >= 0) break; abort(); } while (1);
        if (++n > 4)
            break;
    } while (1);
    return n;
}
static double after(int n) { STOP_IF(n > 99); if (n > 2) return 1.5; else return 2.5; }
static inline int small(int n) { STOP_IF(n > 99); return n * 2; }
static int jump_in(int n) { if (n > 2) goto in; STOP_IF(n > 2); return 3; do { in: n++; } while (n < 10); return n; }
static void labels(void)
{
    int i;
    for (i = 0; i < 12; i++) {
        out(stop(i).b), out(leave(i)), out(go_on(i)), out(inner(i)), out(twice(i));
        out((int)(after(i) * 2)), out(small(i) + small(i + 1)), out(jump_in(i));
        out(back(i));
        out(into_loop(i));
        out(into_if(i));
        out(duff(i + 1));
        out(nest(i));
    }
    out(state("aabbbxabqqabcde"));
}

/* The conversions of small types. */
static int inc(u8 *d) { if (++d[4] == 0) d[3]++; return d[3] * 1000 + d[4]; }
static int pre(u8 a) { int r = ++a; return r; }
static int dec(u8 a) { int r = --a; return r; }
static int inc16(u16 *a) { return ++*a; }
static int plus(u8 *a) { int r = (*a += 200); return r; }
static int set(u8 *a) { int r = (*a = 300); return r; }
static int sdec(s8 *a) { return --*a; }
static u16 word(const u8 *p) { return p[0] << 8 | p[1]; }
static u16 inv(u8 a) { u16 x = ~a; return x; }
static unsigned cmp(u8 a, s8 b) { return (a > b) | (a - 300 < b) << 1; }
static int flag(int x) { bool b = false; int r; b |= x; r = b; b = x; r = r * 10 + b; b++; return r * 10 + b; }
static unsigned udiv(unsigned a, int b) { return a / b + a % b + (a >> 3) + (b >> 3); }
static long long shift(long long a, u8 n)
{
    return (long long)((unsigned long long)a << n) ^ a >> n ^ (long long)((unsigned long long)a >> n);
}
static void numbers(void)
{
    u8 d[8] = {0, 0, 0, 0, 255, 1, 207, 9}, c = 100;
    u16 w = 65535;
    s8 s = -128;
    volatile double big = 3e9, neg = -2.75;
    out(inc(d)), out(pre(255)), out(dec(0)), out(inc16(&w)), out(plus(&c)), out(set(&c));
    out(sdec(&s)), out(word(d + 5)), out(inv(5)), out(cmp(200, -3)), out(flag(0)), out(flag(256));
    out(udiv(0xfffffff0u, 7)), out((int)(shift(-0x123456789abLL, 5) >> 20));
    out((unsigned)big >> 1), out((int)neg), out((int)(long long)(big * 1000 / 7));
    out(-5 / 2), out(-5 % 3), out((int)(0x80000000u / 3)), out((unsigned)-1 > 0), out(-1 < 0u);
    out((int)((float)16777217 - 16777216.0f)), out((int)(0.1 + 0.2 == 0.3)), out((int)(1e10f / 1e5));
    out(sizeof(char) == sizeof('a')), out((int)(0x1.8p3 * 2)), out('\377' < 0), out(L'\x3b1');
}

/* Structures: the layout, bit fields, copies and initial values. */
struct bits { unsigned a : 3; int b : 5; unsigned long long c : 40; bool d : 1; signed char e; };
struct deep { char c; struct { short s; int x[3]; } in; union { int i; u8 b[4]; } u; double d; };
struct __attribute__((packed)) tight { char c; int i; short s; };
static const struct bits first = {5, -3, 0x1234567890ULL, 1, -7};
static struct deep table[3] = {{'a', {1, {2, 3}}, {.b = {1, 2, 3, 4}}, 1.5}, [2] = {.in.x[1] = 9, .d = -2}};
static const int range[8] = {[1 ... 3] = 7, [6] = 1};
static struct deep make(int n) { struct deep d = table[0]; d.in.x[2] = n; d.c = 'z'; return d; }
static int sum(struct deep d, struct bits b) { return d.c + d.in.s + d.in.x[2] + (int)d.d + b.b + (int)(b.c >> 8); }
static void structs(void)
{
    struct bits b = first;
    struct deep d = make(41);
    struct tight t[2] = {{1, 2, 3}, {4, 5, 6}};
    int i;
    b.a += 9, b.b = 31, b.c = ~b.c, b.d = 4;
    out(b.a), out(b.b), out((int)(b.c >> 3)), out(b.d), out(b.e), out(first.b);
    out(offsetof(struct deep, in.x)), out(offsetof(struct deep, d)), out(sizeof(t)), out(t[1].i);
    out(sum(d, first)), out(make(5).in.x[2]), out(table[2].in.x[1]), out((int)table[2].d), out(table[0].u.b[2]);
    out(sum((struct deep){.c = 3, .d = 8}, (struct bits){.c = 4096}));
    for (i = 0; i < 8; i++)
        out(range[i]);
}

/* The preprocessor. */
#define NEG -1
#define CAT_(a, b) a##b
#define CAT(a, b) CAT_(a, b)
#define STR_(...) #__VA_ARGS__
#define STR(...) STR_(__VA_ARGS__)
#define COUNT(...) COUNT_(__VA_ARGS__, 4, 3, 2, 1)
#define COUNT_(a, b, c, d, n, ...) n
#define EMPTY
#define CALL(f, ...) f(1, ##__VA_ARGS__)
#define LIST X(red) X(green) X(blue)
#define X(name) CAT(col_, name),
enum { LIST colors };
#undef X
#define X(name) #name "/"
#if defined(NEG) && NEG < 0 && !defined NONE && (1 ? 2 : 0) == 2 && 'a' == 97
#define IF 3
#elif 1
#define IF 4
#endif
static int one(int a, ...) { return a; }
static void macros(void)
{
    int x = -NEG, y = 3 -NEG, z = 5 - EMPTY-x;
    out(x), out(y), out(z), out(CAT(CAT(1, 2), 3)), out(COUNT(a, b, c)), out(colors), out(IF);
    out(CALL(one)), out(CALL(one, 2, 3));
    text(STR(a  +  "b\n" , 'c')), text(LIST), text(STR(CAT(x, y) NEG));
}

/* Declarations and functions. */
_Static_assert(sizeof(int) == 4 && sizeof(long long) == 8, "the integer types");
static int old(a, b, c) int a; char *b; double c; { return a + b[0] + (int)c; }
static int (*const functions[])(int) = {back, into_loop, abs};
static int total(int n, ...)
{
    va_list ap, copy;
    int s = 0, i;
    va_start(ap, n);
    va_copy(copy, ap);
    for (i = 0; i < n; i++)
        s += i % 2 ? (int)va_arg(ap, double) : va_arg(ap, int);
    s = s * 100 + va_arg(copy, int);
    va_end(copy);
    va_end(ap);
    return s;
}
static int vla(int n)
{
    int i, s = 0;
    for (i = 1; i <= n; i++) {
        int a[i], j;
        for (j = 0; j < i; j++)
            a[j] = j;
        s += a[i - 1] + (int)(sizeof(a) / sizeof(a[0]));
    }
    return s;
}
static int by(const void *a, const void *b) { return *(const int *)a - *(const int *)b; }
/* No file defines the first one, so its address is 0. */
extern int nowhere(int) __attribute__((weak));
__attribute__((weak)) int somewhere(int n) { return n * 3; }
static void functions_(void)
{
    static int calls;
    _Alignas(16) char buf[100];
    int v[] = {5, 3, 9, -1, 7}, i;
    out(old(1, "A", 2.5)), out(total(4, 1, 2.5, 3, 4.5)), out(vla(20)), out((uintptr_t)buf % 16 == 0);
    for (i = 0; i < 3; i++)
        out(functions[i](-4)), out(++calls > 0);
    qsort(v, 5, sizeof(v[0]), by);
    for (i = 0; i < 5; i++)
        out(v[i]);
    snprintf(buf, sizeof(buf), "%5d|%-6s|%08.3f|%llx|%g|%c|%.3s", -42, "ab", 3.14159, 0x123456789abcdefLL, 1e-7,
             'z', "abcdef");
    text(buf);
    out((int)strtol("-0x1f", NULL, 16)), out((int)(strtod("2.5e3", NULL) * 2)), out((int)strlen(strstr("one two", "tw")));
    out(nowhere ? nowhere(1) : 2), out(!nowhere), out(nowhere == NULL), out(somewhere ? somewhere(4) : 5);
}

/* The builtin functions of GCC, with no header. */
static void builtins(void)
{
    volatile int i = 5;
    unsigned char c = 3;
    unsigned short s = 9;
    long long l = 7;
    int e = 7, o;
    const char *p = "a", *q = "b";
    out(__atomic_add_fetch(&i, 2, __ATOMIC_SEQ_CST)), out(i);
    out(__sync_fetch_and_sub(&c, 1)), out(c), out(__sync_add_and_fetch(&s, 5)), out(s);
    out((int)__atomic_exchange_n(&l, 9, __ATOMIC_ACQUIRE)), out((int)l);
    out(__atomic_compare_exchange_n(&i, &e, 1, 0, __ATOMIC_SEQ_CST, __ATOMIC_RELAXED)), out(i);
    out(__sync_bool_compare_and_swap(&i, 2, 8)), out(i), out(__sync_bool_compare_and_swap(&i, 1, 8)), out(i);
    out(__sync_val_compare_and_swap(&i, 8, 11)), out(i), out(__sync_val_compare_and_swap(&i, 8, 12)), out(i);
    text(__sync_lock_test_and_set(&p, q)), text(__atomic_load_n(&p, __ATOMIC_ACQUIRE));
    o = __sync_lock_test_and_set(&i, 1);
    __sync_lock_release(&i);
    __sync_synchronize();
    __atomic_store_n(&s, 77, __ATOMIC_RELEASE);
    out(o), out(i), out(s), out(__sync_fetch_and_or(&s, 0x100)), out(__sync_and_and_fetch(&s, 0xf0f)), out(s);
    out(__builtin_clz(1000)), out(__builtin_ctz(1000)), out(__builtin_popcount(1000)), out(__builtin_ffs(1000));
    out(__builtin_clzll(1)), out(__builtin_expect(o, 11)), out((int)__builtin_strlen("four"));
}

/* The data of a thread. "last" comes after its use. A call puts the
 * values back, because the next one can run in the same thread. */
extern __thread int last;
__thread int three[3] = {1, 2, 3};
static __thread struct { char c; int n[3]; double d; char s[8]; } box = {'x', {4, 5, 6}, 2.5, "tls"};
static __thread int *place, zero;
static int *slot(int i) { return &box.n[i]; }
static void thread_data(void)
{
    int i;
    out(last), out(zero), out(place == NULL);
    place = &three[1];
    for (i = 0; i < 3; i++)
        out(three[i] += i * 10), out(*slot(i) -= i);
    *place += 100, zero++, last--, box.d *= 3, box.s[1] = 'L';
    out(three[1]), out(zero), out(last), out((int)(box.d * 2)), out(box.c), text(box.s);
    out((int)((char *)slot(2) - (char *)slot(0))), out(place - three);
    for (i = 0; i < 3; i++)
        three[i] = i + 1, box.n[i] = i + 4;
    place = NULL, zero = 0, last = 11, box.d = 2.5, box.s[1] = 'l';
}
__thread int last = 11;

/* Copies and fills with each small constant size: a compiler makes loads and
 * stores of them. The areas can overlap, and each argument counts once. */
static u8 *at(u8 *p, int i, int *calls) { ++*calls; return p + i; }
#define COPY(n)                                                                                    \
    for (i = 0; i < 80; i++) a[i] = i * 7 + 3, b[i] = i * 13 + 5;                                  \
    out((int)((u8 *)memcpy(at(a, n % 5, &calls), at(b, n % 3, &calls), n) - a));                   \
    out((int)((u8 *)memset(a + 40, n * 37 - 300, n) - a));                                         \
    memmove(b + n % 7 + 1, b + n % 4, n);                                                          \
    memmove(b + 40 + n % 4, b + 40 + n % 7 + 1, n);                                                \
    for (i = 0; i < 80; i++) out(a[i]), out(b[i]);
static void copies(void)
{
    u8 a[80], b[80];
    int i, calls = 0;
    double d = 1.5;
    uint64_t u;
    struct { int x, y, z; } p = {1, 2, 3}, q;
    struct { struct deep d; int last; } r[2] = {{{'r', {1, {2, 3}}}, 7}}, *s = r;

    COPY(1) COPY(2) COPY(3) COPY(4) COPY(5) COPY(6) COPY(7) COPY(8) COPY(9) COPY(10) COPY(11)
    COPY(12) COPY(13) COPY(14) COPY(15) COPY(16) COPY(17) COPY(20) COPY(23) COPY(24) COPY(25)
    COPY(31) COPY(32) COPY(33)
    out(calls);
    memcpy(&u, &d, sizeof(u));
    out((int)(u >> 32));
    memcpy(&q, &p, sizeof(q));
    memset(&p, 0, sizeof(p));
    out(q.x + q.y * 10 + q.z * 100 + p.x + p.y + p.z);
    r[1] = *s++;
    out(s->d.c + s->d.in.s + s->d.in.x[1] + s->last + (s[-1].last == s[0].last));
}

/* TinyCC keeps local variables in registers, puts the code of a small
 * static function in place of its call, and tests a loop at its end. */
static int steps;
static int fewer(int n) { static int k; return k < n ? ++k : (k = 0); }
static int maybe(int x) { if (x) return steps += x; return -1; }
static int64_t down(int64_t n) { return n < 3 ? n + 1 : down(n - 2) * 3 + n; }
static int in_place(int v, int *p, const char *s) { { extern int steps_at(int); v += steps_at(v); } return v + *p + s[1]; }
int steps_at(int v) { return v * 100; }
static u8 low(int v) { return v; }
static int sizes(int n) { int a[n], i, s = 0; for (i = 0; i < n; i++) a[i] = i * n; for (i = 0; i < n; i++) s += a[i]; return s; }
static int fill(const int *q, int n)
{
    int a[6], i, s = 0;
    for (i = 0; i < 6; i++) a[i] = q[0] * i + n;
    for (i = 0; i < 6; i++) s += a[i];
    return s;
}
static u16 part(u16 a, u16 b) { return b == 0 ? a : a / b; }
static int parts(const u16 *q)
{
    int i, s = 0;
    for (i = 0; i < 4; i++) s = s * 7 + part(q[i + 1], steps_at(i) & 0x1ff);
    return s;
}
static int many(int a, int64_t b, u8 c, s8 d, u16 e, int f, int64_t g, int h, int i, int64_t j)
{
    int k, s = 0;
    for (k = 0; k < 5; k++) a += k, b -= a, c++, d--, e ^= c, f <<= 1, g = g * 3 + b, h -= f, i ^= h, j += i, s += (int)(j ^ g);
    return s + a + (int)b + c + d + e + f + h + i;
}
/* A block in the test of a loop: its labels and its static data are there
 * one time. wcc does not know a label in an expression. */
#ifdef __wasm__
#define NEXT ({ int r; while (!(r = fewer(5)) && s < 3) s++; r; })
#define STEP ({ if (i != 2) s += i; i++; })
#else
#define NEXT ({ int r; again: r = fewer(5); if (!r && s < 3) { s++; goto again; } r; })
#define STEP ({ if (i == 2) goto on; s += i; on: i++; })
#endif
static void loops(void)
{
    const uint64_t mask = 0xffffffff;
    int i, j, s = 0, seven = 7, *p = NULL, n = 2;
    int64_t t = -5, u = 0;
    u16 w = 65530;
    s8 c = 120;

    while (NEXT)
        s += 10;
    out(s);
    for (i = 0; ({ static int k; k = i ? k + 1 : 1; s += k; i < 4; }); STEP)
        s++;
    out(s);
    for (i = 0, j = 10; i < j; i++, j--)
        if (i == 3) continue; else s += i * j;
    do s ^= i; while (i-- > 0 && s != 77);
    out(s), out(maybe(0)), out(maybe(3)), maybe(seven), out(steps), steps = 0;
    out((int)down(20)), out(low(300 + s)), out(in_place(s, &seven, "xyz"));
    out(parts((const u16[]){1, 20000, 30000, 40000, 50000}));
    for (i = 0; i < 300; i++)
        s += sizes(i % 9 + 1);
    out(s), out(many(1, 2, 250, -126, 5, 6, 7, 8, 9, 10));
    /* A pointer to a variable of an earlier round. */
back:
    s += fill(&n, seven);
    if (p)
        s += *p * 1000;
    int z = 5 + seven;
    p = &z;
    if (seven++ < 10)
        goto back;
    out(s);
    for (i = 0; i < 9; i++)
        w += 3, c = (s8)(c + 1), t += w * c, u ^= t, u = (u & (int64_t)mask) + (t >> 3);
    out(w), out(c), out((int)t), out((int)u), out((int)(u >> 32));
    out((int)((uint64_t)t & mask)), out((s < seven) != 0), out(!(s < seven) + (w > 5 && c < 0));
}

/* A division by a constant is a multiplication, and a rotation is one
 * instruction. */
#define DIVIDE(type, n) out((int)((type)v / (n))), out((int)((type)v % (n)));
#define DIVIDE4(n) DIVIDE(int, n) DIVIDE(uint32_t, n) DIVIDE(int64_t, n) DIVIDE(uint64_t, n)
static uint64_t turn(uint64_t x, unsigned n) { return (x >> n) | (x << (64 - n)); }
static uint32_t turn3(uint32_t x) { return (x << 3) ^ (x >> 29); }
static uint32_t no_turn(uint32_t x) { return (x << 3) + (x >> 28); }
static int sign_turn(int x) { return (int)((uint32_t)x << 5) | x >> 27; }
static void divisions(void)
{
    static const int64_t edge[] = {0, 1, -1, 2, 99, -100, INT_MAX, INT_MIN, UINT_MAX, INT64_MAX, INT64_MIN + 1};
    uint64_t seed = 88172645463325252u;
    unsigned i;
    int64_t v;
    volatile uint32_t shared = 0x80000001u;
    volatile double x = 0.0010995563195895365, y = -9.95599819498276e-10;

    for (i = 0; i < 200; i++) {
        seed = turn(seed, 13) * 6364136223846793005u + i;
        v = i < sizeof(edge) / sizeof(edge[0]) ? edge[i] : (int64_t)(seed >> i % 60);
        DIVIDE4(3) DIVIDE4(5) DIVIDE4(7) DIVIDE4(8) DIVIDE4(10) DIVIDE4(60) DIVIDE4(641) DIVIDE4(1000) DIVIDE4(4096)
        DIVIDE4(65535) DIVIDE4(1000000007) DIVIDE4(0x40000000)
        DIVIDE(int, -3) DIVIDE(int, -8) DIVIDE(int, -1000) DIVIDE(int64_t, -16) DIVIDE(uint32_t, 0xfffffff0u)
        out((int)turn(v, 1)), out((int)(turn(v, 63) >> 32)), out(turn3(v)), out(no_turn(v)), out(sign_turn(v));
    }
    out((shared << 1) | (shared >> 31));
    /* A constant has the bits of the same operation at run time. */
    out(x / y == 0.0010995563195895365 / -9.95599819498276e-10);
}

static ERL_NIF_TERM run(ErlNifEnv *env, int argc, const ERL_NIF_TERM argv[])
{
    static void (*const groups[])(void) = {labels, numbers, structs, macros, functions_, builtins, thread_data,
                                          copies, loops, divisions};
    unsigned n;
    if (argc != 1 || !enif_get_uint(env, argv[0], &n) || n >= sizeof(groups) / sizeof(groups[0]))
        return enif_make_badarg(env);
    hash = 2166136261u;
    groups[n]();
    return enif_make_uint(env, hash);
}

static ErlNifFunc funcs[] = {{"run", 1, run}};
ERL_NIF_INIT(lang_nif, funcs, NULL, NULL, NULL, NULL)
