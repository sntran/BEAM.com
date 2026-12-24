/*
 * Wraps of functions of the libc of Cosmopolitan: two that read past the
 * end of their buffer (docs/UPSTREAM.md C33 and C34), and the one that
 * writes the command line of a process of Windows (C86). The emulator is
 * linked with the --wrap flags of LIBC_WRAPS in scripts/steps.sh, and
 * beam_com.c includes this file once. tests/cosmo/libc_edges.c includes it
 * too, and tests the functions on each system.
 */
#ifndef BEAM_COM_LIBC_H
#define BEAM_COM_LIBC_H

#include <limits.h>
#include <stddef.h>
#include <string.h>
#include <uchar.h>

/* memchr() of 0 bytes (C33). On x86_64, the memchr() of Cosmopolitan
 * reads the aligned 16 bytes at s also when n is 0, so memchr(end, c, 0)
 * faults when end is the first byte after a mapping. ERTS makes this call
 * for an empty binary in decode_packet/3. The C standard permits the
 * call, and the result is NULL. memccpy() calls memchr(), so this wrap
 * also covers it. */
void *__real_memchr(const void *s, int c, size_t n);

void *__wrap_memchr(const void *s, int c, size_t n)
{
    return n == 0 ? NULL : __real_memchr(s, c, n);
}

/* strncpy() (C34). The strncpy() of Cosmopolitan calls strlen(src), so
 * it reads the source up to its NUL, also past n bytes. The C standard
 * lets the source be an array with no NUL in its first n bytes, and a
 * read past them faults at the end of a mapping. This one reads at most
 * n bytes of the source. */
char *__wrap_strncpy(char *dst, const char *src, size_t n)
{
    size_t len = strnlen(src, n);

    memcpy(dst, src, len);
    memset(dst + len, 0, n - len);
    return dst;
}

/* mkntcmdline() (C86). On Windows, a new process gets one command line,
 * and the libc makes it from argv. The function of Cosmopolitan writes
 * the backslashes before a quote after it, so \"a\" becomes "\a"\. This
 * one writes them before the quote, two for each one, and is the same in
 * all else: """ for a quote in an argument, quotes around an argument with
 * a space, and C:\dir for /C/dir. GetDosArgv() of the libc and the C
 * runtime of Windows read it. It runs in the child of a fork, so it uses
 * no memory of malloc(). The result is the length, with no NUL. */
void mungentpath(char *path);

size_t __wrap_mkntcmdline(char16_t *line, char *const argv[], size_t size)
{
    char path[PATH_MAX];
    size_t n = 0, slashes, i;
    const char *s;
    unsigned c;
    int quotes, more, first = 1;

#define PUT(unit) (n < size ? (void)(line[n] = (unit)) : (void)0, n++)
    for (; *argv; argv++) {
        s = *argv;
        if (!first)
            PUT(' ');
        first = 0;
        if (s[0] == '/' && (s[1] | 32) >= 'a' && (s[1] | 32) <= 'z' && s[2] == '/' &&
            strlen(s) < sizeof path) {
            mungentpath(strcpy(path, s));
            s = path;
        }
        quotes = !*s || strpbrk(s, "\" \t\v\n");
        if (quotes)
            PUT('"');
        for (slashes = 0; *s;) {
            c = *s++ & 255;
            if (c == '\\') {
                slashes++;
                continue;
            }
            for (i = c == '"' ? slashes * 2 : slashes; i; i--)
                PUT('\\');
            slashes = 0;
            if (c == '"') {
                PUT('"');
                PUT('"');
            } else if (c >= 0300) {
                more = c >= 0360 ? 3 : c >= 0340 ? 2 : 1;
                for (c &= 077 >> more; more && *s; more--)
                    c = c << 6 | (*s++ & 077);
            }
            if (c >= 0x10000) {
                PUT(0xd800 + ((c - 0x10000) >> 10 & 1023));
                c = 0xdc00 + ((c - 0x10000) & 1023);
            }
            PUT(c);
        }
        for (i = quotes ? slashes * 2 : slashes; i; i--)
            PUT('\\');
        if (quotes)
            PUT('"');
    }
#undef PUT
    if (size)
        line[n < size ? n : size - 1] = 0;
    return n;
}

#endif
