#define _COSMO_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include "libc/runtime/runtime.h" /* __get_tmpdir() */
int rs_probe(void);
int main(void) {
  /* On Windows, /tmp is no temporary directory (C90 of docs/UPSTREAM.md).
   * beam.com changes this path, and this program does not have its code. */
  if (!getenv("TMPDIR")) setenv("TMPDIR", __get_tmpdir(), 1);
  int r = rs_probe();
  printf("rs_probe: %d\n", r);
  return r;
}
