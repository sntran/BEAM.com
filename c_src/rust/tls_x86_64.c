/*
 * Usage: tls_x86_64 FILE
 *
 * Changes the thread-local code of a relocatable x86_64 object of Rust
 * (LLVM), in place, to the code that Cosmopolitan runs on each system.
 *
 * Rust gets the address of a thread-local variable from
 * __tls_get_addr(). In the link of a program, ld turns this call into
 * "mov %fs:0,%rax". That is right on Linux only: macOS and Windows keep
 * the thread pointer at another place, and Cosmopolitan 5 has the
 * function __get_tls_rax() for it. cosmocc puts a call of this function
 * into the assembly code of C and C++, but it does not change the code
 * of another compiler.
 *
 * The two forms, with their lengths, and the code that replaces them:
 *
 *   general dynamic (16):              call __get_tls_rax
 *     data16 lea x@tlsgd(%rip),%rdi    lea x@tpoff(%rax),%rax
 *     data16 data16 rex.W              nopl 0(%rax)
 *     call __tls_get_addr@plt
 *
 *   local dynamic (12):                call __get_tls_rax
 *     lea x@tlsld(%rip),%rdi           nopl 0(%rax)
 *     call __tls_get_addr@plt
 *     (then x@dtpoff(%rax))            (then x@tpoff(%rax))
 *
 * The relocation of the call keeps its symbol, __tls_get_addr:
 * rust_link.sh gives this symbol the name __get_tls_rax with objcopy.
 * The new function changes only %rax, so the code around the call stays
 * right. Each other form is an error, because it would crash on macOS
 * and Windows only.
 */
#include <elf.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *file;

static void fail(const char *why, const char *section, unsigned long offset)
{
    fprintf(stderr, "tls_x86_64: %s: %s (section %s, offset 0x%lx)\n", file, why, section, offset);
    exit(1);
}

static int has(const unsigned char *p, const char *bytes, size_t n)
{
    return !memcmp(p, bytes, n);
}

/* The bytes of FILE. The program is short, so it does not free them. */
static unsigned char *load(size_t *size)
{
    FILE *f = fopen(file, "rb");
    unsigned char *p;
    long n;

    if (!f || fseek(f, 0, SEEK_END) || (n = ftell(f)) < (long)sizeof(Elf64_Ehdr) ||
        fseek(f, 0, SEEK_SET) || !(p = malloc(n)) || fread(p, 1, n, f) != (size_t)n)
        fail("cannot read the file", "-", 0);
    fclose(f);
    *size = n;
    return p;
}

static void save(const unsigned char *p, size_t size)
{
    FILE *f = fopen(file, "wb");

    if (!f || fwrite(p, 1, size, f) != size || fclose(f))
        fail("cannot write the file", "-", 0);
}

int main(int argc, char *argv[])
{
    unsigned char *image, *code;
    const char *names, *section, *symbols;
    const Elf64_Ehdr *eh;
    const Elf64_Shdr *sh, *text;
    const Elf64_Sym *sym;
    Elf64_Rela *r, *call;
    size_t size, sections, i, k, n;
    unsigned changed = 0;

    if (argc != 2) {
        fprintf(stderr, "usage: tls_x86_64 FILE\n");
        return 1;
    }
    file = argv[1];
    image = load(&size);
    eh = (const Elf64_Ehdr *)image;
    if (memcmp(eh->e_ident, ELFMAG, SELFMAG) || eh->e_ident[EI_CLASS] != ELFCLASS64 ||
        eh->e_machine != EM_X86_64 || eh->e_type != ET_REL)
        fail("not a relocatable x86_64 object", "-", 0);
    sh = (const Elf64_Shdr *)(image + eh->e_shoff);
    /* An object with 65,280 sections or more (PDFium) has these two numbers
     * in its first section header. */
    sections = eh->e_shnum ? eh->e_shnum : sh[0].sh_size;
    names = (const char *)image +
            sh[eh->e_shstrndx == SHN_XINDEX ? sh[0].sh_link : eh->e_shstrndx].sh_offset;
    if (!sections)
        fail("no section", "-", 0);

    for (i = 0; i < sections; i++) {
        if (sh[i].sh_type != SHT_RELA || !(sh[sh[i].sh_info].sh_flags & SHF_EXECINSTR))
            continue;
        text = &sh[sh[i].sh_info];
        section = names + text->sh_name;
        code = image + text->sh_offset;
        sym = (const Elf64_Sym *)(image + sh[sh[i].sh_link].sh_offset);
        symbols = (const char *)image + sh[sh[sh[i].sh_link].sh_link].sh_offset;
        r = (Elf64_Rela *)(image + sh[i].sh_offset);
        n = sh[i].sh_size / sizeof(*r);

        for (k = 0; k < n; k++) {
            Elf64_Xword o = r[k].r_offset;
            unsigned type = ELF64_R_TYPE(r[k].r_info);

            switch (type) {
            case R_X86_64_TLSGD:
            case R_X86_64_TLSLD:
                /* The next relocation is that of the call. */
                call = &r[k + 1];
                if (k + 1 == n ||
                    strcmp(symbols + sym[ELF64_R_SYM(call->r_info)].st_name, "__tls_get_addr") ||
                    (ELF64_R_TYPE(call->r_info) != R_X86_64_PLT32 &&
                     ELF64_R_TYPE(call->r_info) != R_X86_64_PC32))
                    fail("no call of __tls_get_addr@plt after the address", section, o);
                if (type == R_X86_64_TLSGD) {
                    if (o < 4 || o + 12 > text->sh_size || call->r_offset != o + 8 ||
                        !has(code + o - 4, "\x66\x48\x8d\x3d", 4) ||
                        !has(code + o + 4, "\x66\x66\x48\xe8", 4))
                        fail("unknown code of the general dynamic form", section, o);
                    memcpy(code + o - 4,
                           "\xe8\0\0\0\0"             /* call __get_tls_rax */
                           "\x48\x8d\x80\0\0\0\0"     /* lea x@tpoff(%rax),%rax */
                           "\x0f\x1f\x40",            /* nopl 0(%rax) */
                           16);
                    call->r_offset = o - 3;
                    r[k].r_offset = o + 4;
                    r[k].r_info = ELF64_R_INFO(ELF64_R_SYM(r[k].r_info), R_X86_64_TPOFF32);
                    r[k].r_addend += 4; /* no longer relative to the next instruction */
                } else {
                    if (o < 3 || o + 9 > text->sh_size || call->r_offset != o + 5 ||
                        !has(code + o - 3, "\x48\x8d\x3d", 3) || !has(code + o + 4, "\xe8", 1))
                        fail("unknown code of the local dynamic form", section, o);
                    memcpy(code + o - 3,
                           "\xe8\0\0\0\0"             /* call __get_tls_rax */
                           "\x0f\x1f\x80\0\0\0",      /* nopl 0(%rax) */
                           12);
                    call->r_offset = o - 2;
                    r[k].r_offset = o - 3;
                    r[k].r_info = ELF64_R_INFO(0, R_X86_64_NONE);
                    r[k].r_addend = 0;
                }
                k++;
                changed++;
                break;
            case R_X86_64_DTPOFF32:
                r[k].r_info = ELF64_R_INFO(ELF64_R_SYM(r[k].r_info), R_X86_64_TPOFF32);
                break;
            case R_X86_64_TPOFF32:
                /* "mov %fs:x@tpoff,%REG": an address with no register. */
                if (o >= 2 && (code[o - 2] & 0xc7) == 0x04 && code[o - 1] == 0x25)
                    fail("direct use of a thread-local variable with %fs", section, o);
                break;
            case R_X86_64_GOTTPOFF:
            case R_X86_64_GOTPC32_TLSDESC:
            case R_X86_64_TLSDESC_CALL:
            case R_X86_64_DTPOFF64:
            case R_X86_64_TPOFF64:
                fail("thread-local code of a form that is not known", section, o);
            default:
                break;
            }
        }
    }

    /* "mov %fs:0,%REG" and "add %fs:0,%REG" have no relocation. */
    for (i = 0; i < sections; i++) {
        if (sh[i].sh_type != SHT_PROGBITS || !(sh[i].sh_flags & SHF_EXECINSTR))
            continue;
        code = image + sh[i].sh_offset;
        for (k = 0; k + 9 <= sh[i].sh_size; k++)
            if (code[k] == 0x64 && (code[k + 1] & 0xfb) == 0x48 &&
                (code[k + 2] == 0x8b || code[k + 2] == 0x03) && (code[k + 3] & 0xc7) == 0x04 &&
                has(code + k + 4, "\x25\0\0\0\0", 5))
                fail("direct use of the thread pointer %fs:0", names + sh[i].sh_name, k);
    }
    save(image, size);
    printf("tls_x86_64: %u calls of __tls_get_addr in %s\n", changed, file);
    return 0;
}
