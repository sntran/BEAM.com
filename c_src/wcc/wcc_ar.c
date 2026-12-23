// ar: `wcc -ar rcs LIB.a OBJECT...'.  It writes the format of GNU with a
// symbol table, which load_archive of archive.c reads.

#include "../config.h"
#include "wcc.h"

#include <ar.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "table.h"
#include "util.h"
#include "wasm_obj.h"

typedef struct {
  const char *name;
  unsigned char *data;
  size_t size;
  Vector *symbols;  // <const Name*>
  uint32_t name_offset;  // In the table of the long names.
} Member;

static const char *base_name(const char *path) {
  const char *p = strrchr(path, '/');
  return p != NULL ? p + 1 : path;
}

static void put4be(FILE *fp, uint32_t value) {
  fputc(value >> 24, fp);
  fputc((value >> 16) & 0xff, fp);
  fputc((value >> 8) & 0xff, fp);
  fputc(value & 0xff, fp);
}

static void put_header(FILE *fp, const char *name, size_t size) {
  struct ar_hdr hdr;
  char buf[32];
  memset(&hdr, ' ', sizeof(hdr));
#define PUT(field, str)  do { const char *s_ = (str); memcpy(hdr.field, s_, strlen(s_)); } while (0)
  PUT(ar_name, name);
  PUT(ar_date, "0");
  PUT(ar_uid, "0");
  PUT(ar_gid, "0");
  PUT(ar_mode, "100644");
  snprintf(buf, sizeof(buf), "%zu", size);
  PUT(ar_size, buf);
#undef PUT
  memcpy(hdr.ar_fmag, ARFMAG, sizeof(hdr.ar_fmag));
  fwrite(&hdr, sizeof(hdr), 1, fp);
}

// The global names that an object defines.
static Vector *object_symbols(Member *member) {
  Vector *symbols = new_vector();
  if (member->size < 4 || memcmp(member->data, "\0asm", 4) != 0)
    error("%s: not an object of WebAssembly", member->name);

  FILE *fp = tmpfile();
  if (fp == NULL)
    error("cannot open a temporary file");
  if (fwrite(member->data, 1, member->size, fp) != member->size)
    error("cannot write a temporary file");
  rewind(fp);
  WasmObj *obj = read_wasm(fp, member->name, member->size);
  fclose(fp);
  if (obj == NULL || !obj->linking.exists)
    error("%s: not an object of WebAssembly", member->name);
  for (int i = 0; i < obj->linking.symtab->len; ++i) {
    SymbolInfo *sym = obj->linking.symtab->data[i];
    if (sym->kind == SIK_SYMTAB_SECTION || sym->name == NULL ||
        (sym->flags & (WASM_SYM_UNDEFINED | WASM_SYM_BINDING_LOCAL)) != 0)
      continue;
    vec_push(symbols, sym->name);
  }
  return symbols;
}

static unsigned char *read_file(const char *path, size_t *psize) {
  FILE *fp = fopen(path, "rb");
  if (fp == NULL)
    error("cannot open file: %s", path);
  fseek(fp, 0, SEEK_END);
  long size = ftell(fp);
  if (size < 0)
    error("cannot read file: %s", path);
  rewind(fp);
  unsigned char *data = malloc_or_die(size + 1);
  read_or_die(fp, data, -1, size, path);
  fclose(fp);
  *psize = size;
  return data;
}

// Add a member, or replace the member of the same name.
static void add_member(Vector *members, const char *name, unsigned char *data, size_t size,
                       int count) {
  Member *member = calloc_or_die(sizeof(*member));
  member->name = name;
  member->data = data;
  member->size = size;
  for (int i = 0; i < count; ++i) {
    if (strcmp(((Member*)members->data[i])->name, name) == 0) {
      members->data[i] = member;
      return;
    }
  }
  vec_push(members, member);
}

static void read_members(Vector *members, const char *path) {
  size_t size;
  unsigned char *data = read_file(path, &size);
  if (size == 0)
    return;
  if (size < SARMAG || memcmp(data, ARMAG, SARMAG) != 0)
    error("%s: not an archive", path);
  const char *names = NULL;
  size_t names_size = 0;
  for (size_t pos = SARMAG; pos + sizeof(struct ar_hdr) <= size; ) {
    struct ar_hdr *hdr = (struct ar_hdr*)(data + pos);
    pos += sizeof(*hdr);
    size_t len = strtoul(hdr->ar_size, NULL, 10);
    if (memcmp(hdr->ar_fmag, ARFMAG, sizeof(hdr->ar_fmag)) != 0 || len > size - pos)
      error("%s: malformed archive", path);
    if (hdr->ar_name[0] == '/' && hdr->ar_name[1] == '/') {
      names = (const char*)data + pos;
      names_size = len;
    } else if (hdr->ar_name[0] != '/' || (hdr->ar_name[1] >= '0' && hdr->ar_name[1] <= '9')) {
      const char *p = hdr->ar_name;
      const char *end = p + sizeof(hdr->ar_name);
      if (*p == '/') {
        size_t offset = strtoul(p + 1, NULL, 10);
        if (offset >= names_size)
          error("%s: malformed archive", path);
        p = names + offset;
        end = names + names_size;
      }
      const char *q = memchr(p, '/', end - p);
      if (q == NULL)
        error("%s: malformed archive", path);
      add_member(members, strndup(p, q - p), data + pos, len, 0);
    }
    pos += (len + 1) & ~(size_t)1;
  }
}

static void write_archive(const char *path, Vector *members) {
  uint32_t symbol_count = 0, symbol_size = 0, names_size = 0;
  for (int i = 0; i < members->len; ++i) {
    Member *member = members->data[i];
    member->symbols = object_symbols(member);
    symbol_count += member->symbols->len;
    for (int j = 0; j < member->symbols->len; ++j)
      symbol_size += ((const Name*)member->symbols->data[j])->bytes + 1;
    if (strlen(member->name) > 15) {
      member->name_offset = names_size;
      names_size += strlen(member->name) + 2;
    }
  }

  const uint32_t hdr_size = sizeof(struct ar_hdr);
  uint32_t table_size = 4 + 4 * symbol_count + symbol_size;
  uint32_t offset = SARMAG + hdr_size + ALIGN(table_size, 2);
  if (names_size > 0)
    offset += hdr_size + ALIGN(names_size, 2);

  FILE *fp = fopen(path, "wb");
  if (fp == NULL)
    error("cannot open file: %s", path);
  fwrite(ARMAG, SARMAG, 1, fp);
  put_header(fp, "/", ALIGN(table_size, 2));
  put4be(fp, symbol_count);
  for (int i = 0; i < members->len; ++i) {
    Member *member = members->data[i];
    for (int j = 0; j < member->symbols->len; ++j)
      put4be(fp, offset);
    offset += hdr_size + ALIGN(member->size, 2);
  }
  for (int i = 0; i < members->len; ++i) {
    Member *member = members->data[i];
    for (int j = 0; j < member->symbols->len; ++j) {
      const Name *name = member->symbols->data[j];
      fwrite(name->chars, 1, name->bytes, fp);
      fputc('\0', fp);
    }
  }
  if (table_size & 1)
    fputc('\0', fp);
  if (names_size > 0) {
    put_header(fp, "//", ALIGN(names_size, 2));
    for (int i = 0; i < members->len; ++i) {
      Member *member = members->data[i];
      if (strlen(member->name) > 15)
        fprintf(fp, "%s/\n", member->name);
    }
    if (names_size & 1)
      fputc('\n', fp);
  }
  for (int i = 0; i < members->len; ++i) {
    Member *member = members->data[i];
    char name[24];
    if (strlen(member->name) > 15)
      snprintf(name, sizeof(name), "/%u", member->name_offset);
    else
      snprintf(name, sizeof(name), "%s/", member->name);
    put_header(fp, name, member->size);
    fwrite(member->data, 1, member->size, fp);
    if (member->size & 1)
      fputc('\n', fp);
  }
  if (ferror(fp) | fclose(fp))
    error("cannot write file: %s", path);
}

int ar_main(int argc, char *argv[]) {
  const char *ops = argv[0];
  if (*ops == '-')
    ++ops;
  if (argc < 2) {
    fprintf(stderr, "usage: wcc -ar rcs LIB.a OBJECT...\n");
    return 1;
  }
  const char *path = argv[1];
  Vector *members = new_vector();
  if (strchr(ops, 't') != NULL) {
    read_members(members, path);
    for (int i = 0; i < members->len; ++i)
      puts(((Member*)members->data[i])->name);
    return 0;
  }
  if (strpbrk(ops, "dmpx") != NULL || strpbrk(ops, "rqs") == NULL) {
    fprintf(stderr, "error: wcc -ar: only r, c, s, u, v, D and t\n");
    return 1;
  }
  // read_wasm puts the types of the objects here.
  functypes = new_vector();
  tags = new_vector();
  tables = new_vector();

  if (is_file(path))
    read_members(members, path);
  int count = members->len;
  for (int i = 2; i < argc; ++i) {
    size_t size;
    unsigned char *data = read_file(argv[i], &size);
    add_member(members, base_name(argv[i]), data, size, count);
  }
  write_archive(path, members);
  return 0;
}
