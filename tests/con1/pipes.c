/* pipes PID...: the pipe handles of each process, with the name of the
 * pipe, the end, the state and the number of open handles of the object.
 * State 3: the other end is open. State 4: the other end is closed. */
#include <cosmo.h>
#include <stdio.h>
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

int main(int argc, char **argv) {
  for (int a = 1; a < argc; a++) {
    int64_t p = OpenProcess(0x40 /* PROCESS_DUP_HANDLE */, 0, atoi(argv[a]));
    printf("process %s: %s\n", argv[a], p ? "open" : "no access");
    if (!p) continue;
    for (int64_t h = 4; h < 0x2000; h += 4) {
      int64_t d;
      if (!DuplicateHandle(p, h, GetCurrentProcess(), &d, 0, 0, 2 /* same access */)) continue;
      if (GetFileType(d) == 3) {
        struct NtIoStatusBlock io;
        struct NtFilePipeLocalInformation l = {0};
        struct { uint32_t n; char16_t s[260]; } name = {0};
        char text[261] = {0};
        long rc = NtQueryInformationFile(d, &io, &l, sizeof l, kNtFilePipeLocalInformation);
        if (rc == 0 && NtQueryInformationFile(d, &io, &name, sizeof name, 9 /* FileNameInformation */) >= 0)
          for (unsigned i = 0; i < name.n / 2 && i < 260; i++) text[i] = name.s[i];
        printf("  handle %#5lx %s rc %#lx state %u, %u bytes to read, %u free: %s\n", (long)h,
               l.NamedPipeEnd ? "server" : "client", rc, l.NamedPipeState, l.ReadDataAvailable,
               l.WriteQuotaAvailable, text);
      }
      CloseHandle(d);
    }
    CloseHandle(p);
  }
}
