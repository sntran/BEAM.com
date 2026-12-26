/* The standard descriptors of a program whose grandparent is a program of
 * Cosmopolitan.
 *   inherit HOW LOG   starts PowerShell or cmd, which starts "inherit last LOG"
 *   inherit last LOG  writes the state of its descriptors 0 to 2 to LOG
 * HOW: start (Start-Process: a new console, no inherited handles),
 *      call (PowerShell calls it: the handles are inherited),
 *      cmd (cmd calls it), redirect (cmd calls it with > FILE). */
#include <stdbool.h>
#include <cosmo.h>
#include <fcntl.h>
#include <spawn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>
#include "libc/intrin/fds.h"
#include "libc/nt/files.h"
#include "libc/nt/runtime.h"
#include "libc/sysv/pib.h"

extern char **environ;

static void windows(char *s) {
  if (s[0] == '/' && s[1] && s[2] == '/') s[0] = s[1], s[1] = ':';
  for (; *s; s++) if (*s == '/') *s = '\\';
}

int main(int argc, char **argv) {
  if (argc < 3) return 2;
  if (!strcmp(argv[1], "last")) {
    static const int std[] = {-10, -11, -12};
    FILE *f = fopen(argv[2], "a");
    int bad = 0;
    for (int fd = 0; fd < 3; fd++) {
      uint32_t info = 0;
      struct Fd *p = __get_pib()->fds.p + fd;
      bool32 ok = GetHandleInformation(p->handle, &info);
      if (!ok) bad++;
      fprintf(f, "  fd %d: kind %d, handle %#lx %s, standard handle of Windows %#lx, file type %u\n", fd, p->kind,
              (long)p->handle, ok ? "valid" : "NOT VALID", (long)GetStdHandle(std[fd]), ok ? GetFileType(p->handle) : 0);
    }
    ssize_t n = write(1, "written\n", 8);
    fprintf(f, "  write(1) gives %zd, isatty(1) %d, getpid() %d\n  %s\n", n, isatty(1), getpid(), bad ? "BAD" : "good");
    fclose(f);
    return bad != 0;
  }
  char self[1024], log[1024], cmd[4096];
  strcpy(self, GetProgramExecutableName()), strcpy(log, argv[2]);
  windows(self), windows(log);
  const char *how = argv[1];
  char *ps[] = {"powershell", "-NoProfile", "-Command", cmd, 0}, *cm[] = {"cmd", "/c", cmd, 0};
  if (!strcmp(how, "start"))
    snprintf(cmd, sizeof cmd, "$p = Start-Process -PassThru -WindowStyle Hidden -FilePath '%s' -ArgumentList 'last','%s'; $p.WaitForExit()", self, log);
  else if (!strcmp(how, "call"))
    snprintf(cmd, sizeof cmd, "& '%s' last '%s'", self, log);
  else if (!strcmp(how, "cmd"))
    snprintf(cmd, sizeof cmd, "%s last %s", self, log);
  else
    snprintf(cmd, sizeof cmd, "%s last %s > %s.out", self, log, log);
  FILE *f = fopen(argv[2], "a");
  fprintf(f, "%s:\n", how), fclose(f);
  int pid, status, p[2];
  posix_spawn_file_actions_t fa;
  char out[256] = {0};
  if (pipe2(p, O_CLOEXEC)) return 3;
  posix_spawn_file_actions_init(&fa);
  /* file: the output is a file, and this program writes to it before and
   * after the other one. */
  int file = -1;
  char name[1100];
  if (!strncmp(how, "file", 4)) {
    snprintf(name, sizeof name, "%s.%s", argv[2], how);
    if ((file = open(name, O_RDWR | O_CREAT | O_TRUNC, 0644)) < 0 || write(file, "first\n", 6) != 6) return 5;
    if (!strcmp(how, "filecall")) snprintf(cmd, sizeof cmd, "& '%s' last '%s'", self, log);
    else snprintf(cmd, sizeof cmd, "%s last %s", self, log);
    posix_spawn_file_actions_adddup2(&fa, file, 1);
  } else {
    posix_spawn_file_actions_adddup2(&fa, p[1], 1);
  }
  int err = posix_spawnp(&pid, !strcmp(how, "start") || !strcmp(how, "call") || !strcmp(how, "filecall") ? "powershell.exe" : "cmd.exe", &fa, 0,
                         !strcmp(how, "start") || !strcmp(how, "call") || !strcmp(how, "filecall") ? ps : cm, environ);
  close(p[1]);
  if (err) return printf("posix_spawnp: %s\n", strerror(err)), 4;
  int n = 0; ssize_t r;
  while ((r = read(p[0], out + n, sizeof out - 1 - n)) > 0) n += r;
  waitpid(pid, &status, 0);
  if (file >= 0) {
    char text[200] = {0};
    if (write(file, "third\n", 6) != 6 || pread(file, text, sizeof text - 1, 0) < 0) return 6;
    for (char *c = text; *c; c++) if (*c == '\n' || *c == '\r') *c = ' ';
    f = fopen(argv[2], "a");
    fprintf(f, "  %s: the file has: %s\n", strcmp(text, "first written third ") ? "WRONG" : "right", text), fclose(f);
  }
  f = fopen(argv[2], "a");
  fprintf(f, "  the first program got %d bytes from the pipe, status %#x\n", n, status), fclose(f);
  return 0;
}
