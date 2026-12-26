/* pipes PID...: the pipe handles of each process, with the name of the
 * pipe, the end, the state and the number of open handles of the object.
 * State 3: the other end is open. State 4: the other end is closed. */
#include <cosmo.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <time.h>
#include <unistd.h>
#include <stdlib.h>
#include <string.h>
#include "libc/nt/enum/processaccess.h"
#include "libc/nt/files.h"
#include "libc/nt/nt/file.h"
#include "libc/nt/process.h"
#include "libc/nt/runtime.h"
#include "libc/nt/struct/filepipelocalinformation.h"
#include "libc/nt/struct/iostatusblock.h"
#include "libc/nt/enum/fileinformationclass.h"
#include "libc/nt/synchronization.h"

struct query { int64_t p, h; atomic_int done; char line[600]; };

/* A query can wait for a read of the same pipe with no end, so each one
 * has its own thread. */
static void *ask(void *arg) {
  struct query *q = arg;
  int64_t d;
  if (DuplicateHandle(q->p, q->h, GetCurrentProcess(), &d, 0, 0, 2 /* same access */)) {
    if (GetFileType(d) == 3) {
      struct NtIoStatusBlock io;
      struct NtFilePipeLocalInformation l = {0};
      struct { uint32_t n; char16_t s[260]; } name = {0};
      char text[261] = {0};
      long rc = NtQueryInformationFile(d, &io, &l, sizeof l, kNtFilePipeLocalInformation);
      if (rc == 0 && NtQueryInformationFile(d, &io, &name, sizeof name, 9 /* FileNameInformation */) >= 0)
        for (unsigned i = 0; i < name.n / 2 && i < 260; i++) text[i] = name.s[i];
      snprintf(q->line, sizeof q->line, "  handle %#5lx %s rc %#lx state %u, %u bytes to read, %u free: %s\n", (long)q->h,
               l.NamedPipeEnd ? "server" : "client", rc, l.NamedPipeState, l.ReadDataAvailable,
               l.WriteQuotaAvailable, text);
    }
    CloseHandle(d);
  }
  q->done = 1;
  return 0;
}

int main(int argc, char **argv) {
  setvbuf(stdout, 0, _IONBF, 0);
  for (int a = 1; a < argc; a++) {
    int64_t p = OpenProcess(0x40 /* PROCESS_DUP_HANDLE */, 0, atoi(argv[a]));
    printf("process %s: %s\n", argv[a], p ? "open" : "no access");
    if (!p) continue;
    for (int64_t h = 4; h < 0x800; h += 4) {
      struct query *q = calloc(1, sizeof *q);
      pthread_t t;
      q->p = p, q->h = h;
      if (pthread_create(&t, 0, ask, q)) return 2;
      for (int i = 0; i < 500 && !q->done; i++) if (i > 5) usleep(1000); else sched_yield();
      if (q->done) fputs(q->line, stdout);
      else printf("  handle %#5lx: busy\n", (long)h);
    }
  }
  fflush(stdout);
  TerminateProcess(GetCurrentProcess(), 0);
}
