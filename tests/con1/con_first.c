/* The first process of a console starts programs that call execve().
 *   con_first first COUNT LOG   starts COUNT children, one after the other
 *   con_first child             execve() to "last"
 *   con_first last              writes "made"
 * Each child gets a pipe as its output. The program waits for the end of
 * the pipe and for the status, and it writes to LOG when one is late. A
 * thread makes and closes handles all the time: when a close fails, some
 * other code closed that handle. */
#include <cosmo.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <spawn.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include "libc/nt/runtime.h"
#include "libc/nt/synchronization.h"
#include "libc/nt/events.h"
#include "libc/nt/process.h"
#include "libc/nt/errors.h"

extern char **environ;
static FILE *out;
static atomic_int stop, stolen, turns;

static void *churn(void *arg) {
  int64_t h[8];
  while (!stop) {
    for (int i = 0; i < 8; i++) h[i] = CreateEvent(0, 1, 0, 0);
    for (int i = 0; i < 8; i++) {
      if (!SetEvent(h[i]) || !CloseHandle(h[i])) {
        stolen++;
        fprintf(out, "stolen: handle %#lx, error %u\n", (long)h[i], GetLastError()), fflush(out);
      }
    }
    turns++;
  }
  return 0;
}

struct child { int pid; atomic_int done; int status; };
static void *waiter(void *arg) {
  struct child *c = arg;
  while (waitpid(c->pid, &c->status, 0) < 0 && errno == EINTR) {}
  c->done = 1;
  return 0;
}

static int64_t ms(void) {
  struct timespec t;
  clock_gettime(CLOCK_MONOTONIC, &t);
  return t.tv_sec * 1000 + t.tv_nsec / 1000000;
}

int main(int argc, char **argv) {
  if (argc > 1 && !strcmp(argv[1], "last")) return write(1, "made\n", 5) != 5;
  if (argc > 1 && !strcmp(argv[1], "child")) {
    execve(argv[0], (char *[]){argv[0], "last", 0}, environ);
    return 9;
  }
  int count = atoi(argv[2]), late = 0;
  out = fopen(argv[3], "w");
  const char *self = GetProgramExecutableName();
  pthread_t t;
  int threads = argc > 4 ? atoi(argv[4]) : 1;
  for (int i = 0; i < threads; i++) pthread_create(&t, 0, churn, 0);
  signal(SIGCHLD, SIG_DFL);
  for (int i = 0; i < count; i++) {
    int p[2], q[2];
    struct child *c = calloc(1, sizeof *c);
    posix_spawn_file_actions_t fa;
    if (pipe2(p, O_CLOEXEC) || pipe2(q, O_CLOEXEC)) return perror("pipe2"), 3;
    posix_spawn_file_actions_init(&fa);
    posix_spawn_file_actions_adddup2(&fa, q[0], 0);
    posix_spawn_file_actions_adddup2(&fa, p[1], 1);
    posix_spawn_file_actions_adddup2(&fa, p[1], 2);
    int err = posix_spawn(&c->pid, self, &fa, 0, (char *[]){(char *)self, "child", 0}, environ);
    posix_spawn_file_actions_destroy(&fa);
    close(p[1]), close(q[0]);
    if (err) { fprintf(out, "start %d: posix_spawn: %s\n", i, strerror(err)); late++; continue; }
    pthread_create(&t, 0, waiter, c);
    char buf[64] = {0};
    int n = 0, eof = 0;
    int64_t end = ms() + 8000;
    while (ms() < end && !(eof && c->done)) {
      struct pollfd f = {p[0], POLLIN};
      if (eof) { usleep(1000); continue; }
      if (poll(&f, 1, 100) > 0) {
        ssize_t r = read(p[0], buf + n, sizeof buf - 1 - n);
        if (r > 0) n += r;
        else if (r == 0) eof = 1;
        else { fprintf(out, "start %d: read: %s\n", i, strerror(errno)); eof = 2; }
      }
    }
    if (!eof || !c->done || c->status || strcmp(buf, "made\n")) {
      fprintf(out, "LATE: start %d: end of the pipe %d, waitpid done %d, status %#x, output %d bytes\n", i, eof, c->done, c->status, n);
      fflush(out);
      if (++late >= 5) break;
    }
    close(p[0]), close(q[1]);
    if (i % 100 == 99) {
      fprintf(out, "%d starts, %d late, %d stolen, %d turns\n", i + 1, late, stolen, turns), fflush(out);
    }
  }
  stop = 1;
  fprintf(out, "end: %d late, %d stolen\n", late, stolen);
  fclose(out);
  _Exit(late || stolen);
}
