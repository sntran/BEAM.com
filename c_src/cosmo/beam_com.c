/*
 * BEAM.com multi-call entry point.
 *
 * The emulator, erl_child_setup and inet_gethost are linked into one
 * Actually Portable Executable. The program to run is selected from the
 * base name of argv[0]:
 *
 *   erl_child_setup*  -> the port program forker
 *   inet_gethost*     -> the native name resolver
 *   anything else     -> the BEAM emulator
 *
 * The emulator arguments are made the same way as erlexec would do it
 * for an OTP installation in /zip, from these files in the zip:
 *
 *   /zip/releases/start_erl.data  An OTP release ("ERTS_VSN REL_VSN"):
 *                                 boot releases/REL_VSN/start.boot, with
 *                                 sys.config and vm.args when they exist.
 *   /zip/.args                    More arguments, one on each line
 *                                 (redbean style).
 *
 * When there is neither, the program is a plain beam.smp.
 *
 * When the zip has the beam_com application and no release (the default
 * beam.com), the command line of beam.com runs (run a program or a
 * project, -o to build it, --help, --version; see src/beam_com).
 */
#include <cosmo.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <signal.h>
#include <stdarg.h>
#include <unistd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <spawn.h>
#include <sys/wait.h>
#include <stdbool.h>                         /* for libc/intrin/fds.h */
#include "libc/intrin/fds.h"                 /* struct Fds, kFdEmpty */
#include "libc/sysv/pib.h"                   /* __get_pib() */
#include "libc/dce.h"                        /* IsXnuSilicon() */
#include "libc/dlopen/dlfcn.h"               /* cosmo_dlopen(), cosmo_dltramp() */
#include "libc/sysv/errno.h"                 /* __errno_xnu2linux() */
#if defined(__x86_64__) || defined(__aarch64__) /* UPSTREAM.md C23 */
#include "libc/thread/tls.h"                 /* TIB_FLAG_VFORKED */
#endif
#include "ape/ape.h"                            /* APE_VERSION_STR */
#include "libc/calls/pledge.h"                  /* __pledge_mode */
#include "libc/calls/landlock.h"                /* landlock_create_ruleset() */

/* Cosmopolitan internals used for the Windows setup (see below). */
#include "libc/calls/sysdir.internal.h"     /* GetHostsTxtPath() */
#include "libc/nt/console.h"                /* GetConsoleCP() */
#include "libc/nt/dll.h"                    /* LoadLibrary(), GetProcAddress() */
#include "libc/nt/enum/creationdisposition.h" /* kNtCreateAlways */
#include "libc/nt/enum/fileflagandattributes.h" /* kNtFileAttributeHidden */
#include "libc/nt/enum/processcreationflags.h" /* kNtCreateNoWindow */
#include "libc/nt/files.h"                  /* GetFileAttributes() */
#include "libc/nt/process.h"                /* CreateProcess() */
#include "libc/nt/runtime.h"                /* ExitProcess() */
#include "libc/nt/startupinfo.h"            /* UpdateProcThreadAttribute() */
#include "libc/nt/struct/startupinfoex.h"   /* struct NtStartupInfoEx */
#include "libc/nt/systeminfo.h"             /* GetTempPath() */
#include "libc/proc/ntspawn.h"              /* struct NtSpawnArgs */
#include "libc/runtime/runtime.h"           /* __get_tmpdir() */
#include <pthread.h>                        /* pthread_attr_t */
#include "net/http/escape.h"                /* EncodeBase64() */
#include "third_party/musl/lookup.internal.h" /* __get_resolv_conf() */

/* erts_cosmo.h is included by the compiler (-include). */
#include "erl_version.h"                    /* ERLANG_VERSION */


/*
 * The calling convention of a function of Windows that GetProcAddress()
 * gives: the Microsoft x64 convention in the x86_64 half. In the aarch64
 * half (Windows on ARM64), Windows has the standard convention of the
 * CPU.
 */
#ifdef __x86_64__
#define BEAM_COM_NT_ABI __attribute__((__ms_abi__))
#else
#define BEAM_COM_NT_ABI
#endif

#define BEAM_COM_ROOT "/zip"
#define BEAM_COM_BINDIR "/zip/bin"
#define BEAM_COM_ARGS "/zip/.args"
#define BEAM_COM_RELEASES "/zip/releases"

/*
 * The stacks of new threads (C45 of docs/UPSTREAM.md). On Linux,
 * Cosmopolitan makes each thread stack with MAP_GROWSDOWN, at addresses
 * that it selects below the other maps (slackmap() in
 * libc/intrin/stack.c). It does not do this under QEMU, which IsQemuUser()
 * tells. Rosetta of Apple does not handle these maps as Linux does: the
 * program then faults in memory near the stacks. This IsQemuUser() takes
 * the place of the one of Cosmopolitan, so each thread stack is a plain
 * mmap() with a guard page, on each system. Cosmopolitan calls
 * IsQemuUser() only there and in its check of memory leaks.
 */
int IsQemuUser(void) {
    return 1;
}
#define BEAM_COM_TOOL "/zip/lib/beam_com/ebin/beam_com.app"
#define BEAM_COM_ALLOW "/zip/.allow"

/* SIGSYS of a port program (UPSTREAM.md C70). On macOS and the BSD
 * systems, the runtime of Cosmopolitan ignores SIGSYS at its start
 * (libc/runtime/cosmo2.c), so that a system call that the kernel does not
 * know gives ENOSYS. An exec keeps an ignored signal, so a port program
 * got SIGSYS ignored. With the usual OTP, it gets the default action.
 *
 * The emulator is linked with -Wl,--wrap=__sys_execve (EXEC_WRAPS of
 * scripts/steps.sh). Each execve() of Cosmopolitan, and ape_execve(),
 * comes to this system call, also the tries of the APE loader and of
 * /bin/sh. In a child of erl_child_setup, SIGSYS gets its default action
 * for the system call only. Between the two calls of sigaction() runs
 * only the execve system call, which each kernel knows, so no system call
 * can give SIGSYS there. When the call fails, SIGSYS is ignored again.
 *
 * Caution: a disposition is for the whole process. A child of
 * erl_child_setup has one thread (erl_child_setup has one thread, C36),
 * so no other thread makes a system call in that time. Thus the reset is
 * only in such a child: beam_com_helper_fork() sets port_child in it. Not
 * a compare of getpid(): Cosmopolitan keeps the pid in __pid, and the
 * fork() of libSystem on macOS arm64 does not change it. The VM, which
 * has threads, keeps SIGSYS ignored at its own execve(). */
static int port_child;
int __real___sys_execve(const char *path, char *const argv[], char *const envp[]);

int __wrap___sys_execve(const char *path, char *const argv[], char *const envp[])
{
    struct sigaction sa;
    int rc, err;

    if (!IsBsd() || !port_child)
        return __real___sys_execve(path, argv, envp);
    memset(&sa, 0, sizeof(sa));
    sigemptyset(&sa.sa_mask);
    sa.sa_handler = SIG_DFL;
    sigaction(SIGSYS, &sa, NULL);
    rc = __real___sys_execve(path, argv, envp);
    err = errno;
    /* Not the old action of sigaction(): Cosmopolitan set SIG_IGN with
     * sys_sigaction(), and its table of the handlers does not know it. */
    sa.sa_handler = SIG_IGN;
    sigaction(SIGSYS, &sa, NULL);
    errno = err;
    return rc;
}

/* close() with the lock of the file descriptor table (UPSTREAM.md C25).
 * The emulator is linked with -Wl,--wrap=close (build.sh), so each call
 * of close() comes here.
 *
 * The close() of Cosmopolitan 5.1.0 marks the entry of a descriptor in
 * its table as reserved, calls the close system call, and then clears the
 * entry. In that gap, another thread can open a file and get the same
 * number from the kernel. When that thread closes its file before the
 * first thread clears the entry, close() gives EBADF, and the file stays
 * open for ever. With the lock, the second close() waits for the first.
 * The lock is recursive.
 *
 * posix_spawn() also comes here: since 5.1.0, it runs its file actions in
 * a child of vfork(). On Windows, this child is a part of this process,
 * with a table of its own that has the handles of the parent. Its close()
 * only clears an entry of that table. So the code for a pipe and a socket
 * of the parent must not run for it. A descriptor that is not open is no
 * error there: spawn_nt_files() closes each number. */
int __real_close(int fd);
/* From libc/calls/state.internal.h, which cannot be included here: it
 * includes libc/thread/tls.h, which stops with #error in the dependency
 * pass of cosmocc, where no CPU is defined (UPSTREAM.md C23). */
void __fds_lock(void);
void __fds_unlock(void);
#define g_fds (__get_pib()->fds) /* the table of the descriptors */

/* beam_com_pipe.c: at the close of a pipe, a byte that waits in it
 * stays until the reader takes it. Weak: not each program of this file
 * has beam_com_pipe.o. */
void beam_com_pipe_forget(int fd) __attribute__((__weak__));
void beam_com_sock_close(int fd) __attribute__((__weak__));

int __wrap_close(int fd)
{
    int rc;

#ifdef TIB_FLAG_VFORKED
    if (__tls_enabled && (__get_tls()->tib_flags & TIB_FLAG_VFORKED)) {
        if (IsWindows() && fd >= 0 &&
            ((size_t)fd >= g_fds.n || g_fds.p[fd].kind == kFdEmpty || g_fds.p[fd].kind == kFdReserved))
            return 0;
        return __real_close(fd);
    }
#endif
    /* Before the lock: it can call getsockopt() and setsockopt(). */
    if (beam_com_sock_close)
        beam_com_sock_close(fd);
    __fds_lock();
    if (beam_com_pipe_forget)
        beam_com_pipe_forget(fd);
    rc = __real_close(fd);
    __fds_unlock();
    return rc;
}

/* mkdir() of a directory that exists (UPSTREAM.md C27). The emulator is
 * linked with -Wl,--wrap=mkdir (build.sh). On Windows, Cosmopolitan's
 * mkdir() of a drive root ("/C") gives EACCES (CreateDirectory() is
 * denied), not EEXIST. Elixir's File.mkdir_p/1 makes each parent from
 * the root and accepts only EEXIST for one that exists, so it failed
 * for each absolute path. POSIX gives EEXIST when the path exists. */
int __real_mkdir(const char *path, mode_t mode);

#include "beam_com_fs.h"

/* The sandbox of the paths of Windows checks mkdir() and chown() too
 * (c_src/cosmo/beam_com_fs.c). */
int __wrap_mkdir(const char *path, mode_t mode)
{
    struct stat st;
    int rc, e;

    if (beam_com_fs_check(path, 1))
        return -1;
    rc = __real_mkdir(path, mode);
    e = errno;

    if (rc == -1 && e == EACCES && beam_com_is_windows())
        errno = stat(path, &st) == 0 ? EEXIST : e;
    return rc;
}

/* The names of new files and directories (UPSTREAM.md C89). Since 5.1.0,
 * mkdir(), rename(), mknod() and open() with O_CREAT refuse a name (EILSEQ)
 * that has a newline, a tab or bytes that are not UTF-8, or that ends with
 * a dot or a space. The check permits "." and "..", but it finds them only
 * in a path with no slash: mkdir("a/..") gave EILSEQ, not EEXIST, and thus
 * File.mkdir_p("a/../b") of Elixir failed. The emulator is linked with
 * -Wl,--wrap=__is_evil_path (NAME_WRAPS of steps.sh). As in a native BEAM,
 * the kernel of a Unix system decides. On Windows, "foo." would make the
 * file "foo", so the check stays, for the last part of the path only. */
bool __real___is_evil_path(const char *path);
bool __wrap___is_evil_path(const char *path);

bool __wrap___is_evil_path(const char *path)
{
    const char *name, *end = path + strlen(path);

    if (!beam_com_is_windows())
        return false;
    while (end > path && end[-1] == '/')
        end--;
    for (name = end; name > path && name[-1] != '/';)
        name--;
    return __real___is_evil_path(name);
}

/* /tmp on Windows (UPSTREAM.md C90). Before 5.1.0, Cosmopolitan took /tmp
 * for the temporary directory of the user. Now it is \tmp of the system
 * drive, which most computers do not have. Code for Unix writes to /tmp
 * when no variable names another directory: a project, the std of Rust,
 * SQLite, and the NIF libraries of Linux. The emulator is linked with
 * -Wl,--wrap for the two functions that make a path of Windows (PATH_WRAPS
 * of steps.sh). */
int __real___mkntpath(const char *path, char16_t *out);
int __real___mkntpathat(int dir, const char *path, char16_t *out);
int __wrap___mkntpath(const char *path, char16_t *out);
int __wrap___mkntpathat(int dir, const char *path, char16_t *out);

/* PATH, or for a path in /tmp the same path in the directory of
 * GetTempPath(), in the SIZE bytes of BUF. */
static const char *windows_tmp(const char *path, char *buf, size_t size)
{
    char16_t dir[PATH_MAX];
    const char *rest = path + 4;
    size_t n;

    if (strncmp(path, "/tmp", 4) != 0 || (*rest && *rest != '/') ||
        !(n = GetTempPath(PATH_MAX, dir)) || n >= PATH_MAX)
        return path;
    while (*rest == '/')
        rest++;
    /* The result of GetTempPath() ends with a backslash. */
    n = tprecode16to8(buf, size, dir).ax;
    if (n + strlen(rest) >= size)
        return path;
    strcpy(buf + n, rest);
    return buf;
}

int __wrap___mkntpath(const char *path, char16_t *out)
{
    char buf[PATH_MAX * 4];

    return __real___mkntpath(windows_tmp(path, buf, sizeof(buf)), out);
}

int __wrap___mkntpathat(int dir, const char *path, char16_t *out)
{
    char buf[PATH_MAX * 4];

    return __real___mkntpathat(dir, windows_tmp(path, buf, sizeof(buf)), out);
}

/* The drive in a path of Windows (UPSTREAM.md C97). Since 5.1.0, a path on
 * the system drive has no drive: getcwd() gives /Users/me, not /C/Users/me.
 * The libc writes a path as C:\Users\me in the arguments and the variables
 * of a program only when it starts with a drive. So a program of Windows,
 * for example the tailwind of a Phoenix project, got /Users/me/deps in
 * NODE_PATH. This gives each path its drive again (PATH_WRAPS). It also
 * runs before the start of the runtime, so it uses no thread-local data
 * except errno. */
int __real___mkunixpath(const char16_t *path, char *out);
int __wrap___mkunixpath(const char16_t *path, char *out);

static int nt_slash(char16_t c)
{
    return c == '\\' || c == '/';
}

/* The drive of a path with a drive and a slash, or 0. */
static char nt_drive(const char16_t *path)
{
    /* \\?\C:\dir, \\.\C:\dir and \??\C:\dir */
    if (nt_slash(path[0]) && (nt_slash(path[1]) || path[1] == '?') &&
        (path[2] == '?' || path[2] == '.') && nt_slash(path[3]))
        path += 4;
    if ((path[0] | 32) < 'a' || (path[0] | 32) > 'z' || path[1] != ':' || !nt_slash(path[2]))
        return 0;
    return path[0];
}

int __wrap___mkunixpath(const char16_t *path, char *out)
{
    /* Before the call: GetProgramExecutableName() gives one buffer for both
     * paths. */
    char drive = nt_drive(path);
    int n = __real___mkunixpath(path, out);

    if (n < 0 || !drive)
        return n;
    if (out[0] == '/' && (out[1] | 32) == (drive | 32) && (out[2] == '/' || !out[2]))
        return n;
    if (n + 2 >= PATH_MAX) {
        errno = ENAMETOOLONG;
        return -1;
    }
    memmove(out + 2, out, n + 1);
    out[0] = '/';
    out[1] = drive;
    return n + 2;
}

/* The Hidden attribute of a file on Windows (UPSTREAM.md C100). Since
 * 5.1.0, a new file with a dot at the start of its name is hidden, and it
 * stays hidden when rename() gives it another name. Windows then refuses to
 * write a new content over it (EACCES), and the Explorer does not show it:
 * for example the output of -o, and each file that a program writes as
 * .name.tmp first. This makes no file hidden, and a hidden file stays so
 * when a program writes over it (FILE_WRAPS). */
int64_t __real_CreateFile(const char16_t *path, uint32_t access, uint32_t share,
                          const struct NtSecurityAttributes *security, int disposition,
                          uint32_t attributes, int64_t from);
int64_t __wrap_CreateFile(const char16_t *path, uint32_t access, uint32_t share,
                          const struct NtSecurityAttributes *security, int disposition,
                          uint32_t attributes, int64_t from);

int64_t __wrap_CreateFile(const char16_t *path, uint32_t access, uint32_t share,
                          const struct NtSecurityAttributes *security, int disposition,
                          uint32_t attributes, int64_t from)
{
    uint32_t old;

    attributes &= ~kNtFileAttributeHidden;
    if (disposition == kNtCreateAlways && (old = GetFileAttributes(path)) != -1u)
        attributes |= old & (kNtFileAttributeHidden | kNtFileAttributeSystem);
    return __real_CreateFile(path, access, share, security, disposition, attributes, from);
}

/* The console of a new program on Windows (UPSTREAM.md C102). When a process
 * has no console window (a service, or a program that another one starts
 * with no window), 5.1.0 starts each program with no console at all
 * (DETACHED_PROCESS), so that no window opens. But PowerShell and other
 * programs of .NET then stop at once, with status 0 and no output. This
 * gives the program the console of this process, or a new one with no
 * window when this process has none (CONSOLE_WRAPS). */
uint32_t __wrap___get_creation_flags_nt(void);

uint32_t __wrap___get_creation_flags_nt(void)
{
    uint32_t flags = __get_pib()->dwCreationFlags;

    if (!(flags & kNtDetachedProcess) && !GetConsoleCP())
        flags |= kNtCreateNoWindow;
    return flags;
}

/* The console of a program that execve() starts on Windows (UPSTREAM.md
 * C103). execve() makes a new process, and names the parent of this process
 * as its parent. Windows then takes the console from the parent, at the
 * handle number that the console has in this process. The number is
 * different when the parent is the first program of its console, or has no
 * console: the new program stops with status 31 (ERROR_GEN_FAILURE), before
 * its first instruction. This gives the parent a handle of the console of
 * this process, and names this handle to CreateProcess() with the attribute
 * that ConPTY has for it (Windows 10 1809 or later). */
#define NT_ATTRIBUTE_PSEUDOCONSOLE 0x00020016

/* What an HPCON of Windows points to. Only the reference has a value here. */
struct nt_pseudoconsole {
    int64_t signal;
    int64_t reference;
    int64_t conhost;
};

typedef int64_t(BEAM_COM_NT_ABI *nt_BaseGetConsoleReference)(void);

static _Thread_local const struct NtSpawnArgs *console_args;

int __real_ntspawn(struct NtSpawnArgs *args);
int __wrap_ntspawn(struct NtSpawnArgs *args);

int __wrap_ntspawn(struct NtSpawnArgs *args)
{
    int rc;

    if (args->opt_hParentProcess && args->opt_hParentProcess != GetCurrentProcess() &&
        !(args->dwCreationFlags & (kNtDetachedProcess | kNtCreateNoWindow)))
        console_args = args;
    rc = __real_ntspawn(args);
    console_args = NULL;
    return rc;
}

/* The handle of the console of this process, or 0. */
static int64_t console_reference(void)
{
    nt_BaseGetConsoleReference get = (nt_BaseGetConsoleReference)GetProcAddress(
        GetModuleHandle("kernelbase.dll"), "BaseGetConsoleReference");

    return get ? get() : 0;
}

bool32 __real_CreateProcess(const char16_t *program, char16_t *command,
                            const struct NtSecurityAttributes *process,
                            const struct NtSecurityAttributes *thread, bool32 inherit,
                            uint32_t flags, void *env, const char16_t *cwd,
                            const struct NtStartupInfo *info,
                            struct NtProcessInformation *result);
bool32 __wrap_CreateProcess(const char16_t *program, char16_t *command,
                            const struct NtSecurityAttributes *process,
                            const struct NtSecurityAttributes *thread, bool32 inherit,
                            uint32_t flags, void *env, const char16_t *cwd,
                            const struct NtStartupInfo *info,
                            struct NtProcessInformation *result);

bool32 __wrap_CreateProcess(const char16_t *program, char16_t *command,
                            const struct NtSecurityAttributes *process,
                            const struct NtSecurityAttributes *thread, bool32 inherit,
                            uint32_t flags, void *env, const char16_t *cwd,
                            const struct NtStartupInfo *info,
                            struct NtProcessInformation *result)
{
    const struct NtSpawnArgs *args = console_args;
    struct nt_pseudoconsole console = {0};
    struct NtStartupInfoEx ex;
    _Alignas(16) char memory[256];
    size_t size = sizeof(memory);
    int64_t reference;
    uint32_t error;
    bool32 list, ok;

    if (!args || !(reference = console_reference()) ||
        !DuplicateHandle(GetCurrentProcess(), reference, args->opt_hParentProcess,
                         &console.reference, 0, true, kNtDuplicateSameAccess))
        return __real_CreateProcess(program, command, process, thread, inherit, flags, env,
                                    cwd, info, result);
    ex.StartupInfo = *info;
    ex.lpAttributeList = (struct NtProcThreadAttributeList *)memory;
    list = InitializeProcThreadAttributeList(ex.lpAttributeList, 3, 0, &size);
    if (list &&
        UpdateProcThreadAttribute(ex.lpAttributeList, 0, kNtProcThreadAttributeParentProcess,
                                  &args->opt_hParentProcess,
                                  sizeof(args->opt_hParentProcess), NULL, NULL) &&
        (!args->dwExplicitHandleCount ||
         UpdateProcThreadAttribute(
             ex.lpAttributeList, 0, kNtProcThreadAttributeHandleList,
             args->opt_lpExplicitHandleList,
             args->dwExplicitHandleCount * sizeof(*args->opt_lpExplicitHandleList), NULL,
             NULL)) &&
        UpdateProcThreadAttribute(ex.lpAttributeList, 0, NT_ATTRIBUTE_PSEUDOCONSOLE, &console,
                                  sizeof(void *), NULL, NULL))
        info = &ex.StartupInfo;
    ok = __real_CreateProcess(program, command, process, thread, inherit, flags, env, cwd,
                              info, result);
    /* The caller looks at the error of CreateProcess(). */
    error = GetLastError();
    if (list)
        DeleteProcThreadAttributeList(ex.lpAttributeList);
    DuplicateHandle(args->opt_hParentProcess, console.reference, 0, NULL, 0, false,
                    kNtDuplicateCloseSource);
    SetLastError(error);
    return ok;
}

/* readdir() of a directory with large offsets (UPSTREAM.md C80). The
 * emulator is linked with -Wl,--wrap=lseek (DIR_WRAPS of steps.sh). On
 * FreeBSD and NetBSD, readdir() of Cosmopolitan asks for the offset of the
 * directory before it reads each buffer, and stops the program when the
 * offset is above INT_MAX, as the offsets of ZFS can be. readdir() uses
 * this offset only for telldir() and seekdir(), which the emulator does
 * not call. So a directory gives INT_MAX at most. The offset of a file
 * does not change. */
int64_t __real_lseek(int fd, int64_t offset, int whence);
int64_t __wrap_lseek(int fd, int64_t offset, int whence);

int64_t __wrap_lseek(int fd, int64_t offset, int whence)
{
    int64_t rc = __real_lseek(fd, offset, whence);
    struct stat st;

    if ((rc > INT_MAX || rc < -1) && !offset && whence == SEEK_CUR &&
        (IsFreebsd() || IsNetbsd()) && !fstat(fd, &st) && S_ISDIR(st.st_mode))
        rc = INT_MAX;
    return rc;
}

/* chown() with no change (UPSTREAM.md C28). The emulator is linked with
 * -Wl,--wrap=chown (build.sh). prim_file:write_file_info/3 (for example
 * file:change_mode/2, file:change_time/2 and File.touch/1 of Elixir)
 * always sets the owner, with -1 and -1 when the owner does not change.
 * File.cp/3 of Elixir copies the owner of the source, for example in
 * "mix release". Some systems refuse such a call, although it changes
 * no owner:
 *
 * - Cosmopolitan's chown() gives ENOSYS on Windows.
 * - The sandbox of Linux refuses it (no promise "chown"), and Seatbelt
 *   of macOS and unveil() of OpenBSD can refuse it.
 *
 * Then the change of the mode or of the times after it failed (#172).
 *
 * So the wrap calls the real chown() first: where the system permits
 * the call, the result is that of the system. For example Linux clears
 * the setuid and setgid bits of a file at each chown(), also with -1
 * and -1. When the system refuses the call with ENOSYS, EPERM or EACCES,
 * and the call changes no owner and no group, the wrap gives 0 when the
 * path exists, else the error of stat() (ENOENT, on which File.touch/1
 * makes the file). No owner changes, so the result of 0 gives no user a
 * right. The setuid and setgid bits then stay. */
int __real_chown(const char *path, uid_t owner, gid_t group);

int __wrap_chown(const char *path, uid_t owner, gid_t group)
{
    struct stat st;
    int e;

    if (beam_com_fs_check(path, 1))
        return -1;
    if (__real_chown(path, owner, group) == 0)
        return 0;
    e = errno;
    if (e != ENOSYS && e != EPERM && e != EACCES)
        return -1;
    if (stat(path, &st) != 0)
        return -1;
    if ((owner == (uid_t)-1 || owner == st.st_uid) && (group == (gid_t)-1 || group == st.st_gid))
        return 0;
    errno = e;
    return -1;
}

#include "beam_com_net.h"
#include "beam_com_seatbelt.h"
#include "beam_com_nif.h"
#include "beam_com_zipexec.h"

extern int erl_child_setup_main(int argc, char **argv);
extern int inet_gethost_main(int argc, char **argv);
extern int epmd_main(int argc, char **argv);
extern int beam_com_inotifywait_main(int argc, char **argv);
extern int beam_com_mac_listener_main(int argc, char **argv);
extern int beam_com_ssh_agent_main(int argc, char **argv);
extern const char *const beam_com_cc_names[];
extern const char *const beam_com_sh_names[];
extern int beam_com_cc_main(const char *name, int argc, char **argv);
extern int beam_com_sha1dc_main(int argc, char **argv);

struct arglist {
    char **v;
    int n;
    int cap;
};

/*
 * On Windows, Cosmopolitan's _Exit() gives Windows the POSIX wait status
 * (status << 8): cmd, PowerShell and other Windows programs then see 256
 * for status 1 (a Cosmopolitan parent decodes it). BEAM.com gives
 * Windows the status itself. For exit(), the status is given after the
 * exit handlers, in the last destructor (priority 101 runs last).
 */
static int windows_exit_status = -1;

__attribute__((__destructor__(101))) static void windows_exit(void)
{
    if (windows_exit_status >= 0)
        ExitProcess(windows_exit_status);
}

void beam_com_exit(int status, int flush)
{
    status &= 255;
    if (beam_com_is_windows()) {
        if (!flush)
            ExitProcess(status);
        windows_exit_status = status;
    }
    if (flush)
        exit(status);
    _exit(status);
}

static void die(const char *what)
{
    fprintf(stderr, "beam.com: %s: %s\n", what, strerror(errno));
    beam_com_exit(127, 1);
}

/* Writes all of BUF to the descriptor FD, and stops at an error. */
static void verbose_write(int fd, const char *buf, size_t n)
{
    ssize_t w;

    while (n > 0) {
        w = write(fd, buf, n);
        if (w < 0 && errno == EINTR)
            continue;
        if (w <= 0)
            return;
        buf += w;
        n -= (size_t)w;
    }
}

/*
 * A line of BEAM_COM_VERBOSE on stderr, with one write(). stderr has no
 * buffer, so fprintf() can write one line in parts. tests/run.sh puts
 * the output and the errors of a program and of its children into one
 * file, and the output of another process then went into a line in
 * parts ("beam.com: executing:script ok"). This function calls no
 * malloc(): zip_exec() and ape_execve() can run in a child of vfork().
 * A line longer than the buffer is cut, and ends with a newline.
 */
static void verbose(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void verbose(const char *fmt, ...)
{
    char line[2 * PATH_MAX + 256];
    va_list ap;
    int n;

    if (!getenv("BEAM_COM_VERBOSE"))
        return;
    va_start(ap, fmt);
    n = vsnprintf(line, sizeof(line), fmt, ap);
    va_end(ap);
    if (n < 0)
        return;
    if ((size_t)n >= sizeof(line)) {
        n = sizeof(line) - 1;
        line[n - 1] = '\n';
    }
    verbose_write(2, line, (size_t)n);
}

static void push(struct arglist *l, char *arg)
{
    if (l->n + 1 >= l->cap) {
        l->cap = l->cap ? l->cap * 2 : 32;
        l->v = realloc(l->v, l->cap * sizeof(char *));
        if (!l->v)
            die("realloc");
    }
    l->v[l->n++] = arg;
    l->v[l->n] = NULL;
}

/* The line "beam.com: executing: ARG..." of BEAM_COM_VERBOSE, with one
 * write(), as verbose() does. It can be longer than the buffer of
 * verbose(), so it takes its buffer from malloc(): only the launcher
 * calls it, before the VM starts. */
static void verbose_args(const struct arglist *all)
{
    static const char head[] = "beam.com: executing:";
    size_t n = sizeof(head), at;
    char *line;
    int i;

    for (i = 0; i < all->n; i++)
        n += 1 + strlen(all->v[i]);
    if (!(line = malloc(n)))
        return;
    memcpy(line, head, sizeof(head) - 1);
    at = sizeof(head) - 1;
    for (i = 0; i < all->n; i++) {
        line[at++] = ' ';
        memcpy(line + at, all->v[i], strlen(all->v[i]));
        at += strlen(all->v[i]);
    }
    line[at++] = '\n';
    verbose_write(2, line, at);
    free(line);
}

static int starts_with(const char *s, const char *prefix)
{
    return strncmp(s, prefix, strlen(prefix)) == 0;
}

/*
 * Put one user argument in the correct list. As with erl, an argument
 * that starts with '+' is an emulator flag: "+S 2" becomes "-S 2" in
 * front of the first "--". The next argument is the value of the flag
 * when it does not start with '-' or '+'.
 */
static void add_user_arg(struct arglist *emu, struct arglist *init,
                         char **args, int *i, int n, int *extra)
{
    char *arg = args[*i];

    if (!*extra && arg[0] == '+' && arg[1] != '\0') {
        char *flag = strdup(arg);
        if (!flag)
            die("strdup");
        flag[0] = '-';
        push(emu, flag);
        if (*i + 1 < n && args[*i + 1][0] != '-' && args[*i + 1][0] != '+')
            push(emu, args[++*i]);
        return;
    }
    if (strcmp(arg, "-extra") == 0)
        *extra = 1;
    push(init, arg);
}

/*
 * Read /zip/.args. Each line is one argument. Blank lines and lines
 * that start with '#' are ignored. Returns 0 when there is no file.
 */
static int read_lines(const char *path, struct arglist *out)
{
    FILE *f;
    char *line = NULL;
    size_t cap = 0;
    ssize_t len;

    if (!(f = fopen(path, "r")))
        return 0;
    while ((len = getline(&line, &cap, f)) != -1) {
        while (len > 0 && (line[len - 1] == '\n' || line[len - 1] == '\r'))
            line[--len] = '\0';
        if (len == 0 || line[0] == '#')
            continue;
        push(out, strdup(line));
    }
    free(line);
    fclose(f);
    return 1;
}

static int read_zip_args(struct arglist *out)
{
    return read_lines(BEAM_COM_ARGS, out);
}

/*
 * --- The APE loader on Linux -------------------------------------------
 *
 * BEAM.com executes its own file again for the helper programs
 * (erl_child_setup, inet_gethost, epmd), and a program can start its own
 * file in erl mode. The Linux kernel cannot start an APE file itself:
 * Cosmopolitan's execve() tries the kernel, and only on ENOEXEC it starts
 * the APE loader (libc/proc/execve-sysv.c). On WSL, the binfmt_misc entry
 * WSLInterop accepts the "MZ" of the APE file, and the kernel starts the
 * file as a Windows program. Cosmopolitan then stops on the Windows side
 * with "APE is running on WIN32 inside WSL" (UPSTREAM.md C31), and ERTS
 * gets no erl_child_setup.
 *
 * When a loader runs this process (the shell script of the APE file
 * starts it, or binfmt_misc, or the user), /proc/self/exe is the loader,
 * not the program file. Then BEAM.com starts an APE file with that
 * loader ("ape - PROG ARGV0 ARGV1 ..."), and the kernel never sees the
 * APE file. A native file (assimilated, or made with --target) is
 * /proc/self/exe itself, and the kernel starts it as before.
 */

/* The file starts with the magic of an APE file. */
static int is_ape_file(const char *path)
{
    char buf[8];
    int fd, ok;

    if ((fd = open(path, O_RDONLY | O_CLOEXEC)) == -1)
        return 0;
    ok = read(fd, buf, 8) == 8 &&
         (memcmp(buf, "MZqFpD='", 8) == 0 || memcmp(buf, "jartsr='", 8) == 0);
    close(fd);
    return ok;
}

/* 1 when an APE loader runs this process on Linux: the program file is
 * an APE file and /proc/self/exe is another file. buf gets the path of
 * the loader, or "" when the loader file was removed ("PATH (deleted)"):
 * /proc/self/exe starts it all the same. 0 also when the path that
 * readlink() gives is not the file of /proc/self/exe: an emulator such
 * as qemu-user runs the process (it gives the path of its guest program,
 * which the kernel cannot start). */
static int ape_loader(char *buf, size_t size)
{
    const char *exe = GetProgramExecutableName();
    struct stat self, prog, link;
    ssize_t n;

    buf[0] = '\0';
    if (!IsLinux() || !exe || !*exe || stat("/proc/self/exe", &self) == -1 ||
        stat(exe, &prog) == -1 ||
        (self.st_dev == prog.st_dev && self.st_ino == prog.st_ino) ||
        !is_ape_file(exe))
        return 0;
    if ((n = readlink("/proc/self/exe", buf, size - 1)) <= 0 || buf[0] != '/') {
        buf[0] = '\0';
        return 0;
    }
    buf[n] = '\0';
    if (n > 10 && strcmp(buf + n - 10, " (deleted)") == 0) {
        buf[0] = '\0';
        return 1;
    }
    if (stat(buf, &link) == -1 || link.st_dev != self.st_dev || link.st_ino != self.st_ino) {
        buf[0] = '\0';
        return 0;
    }
    return 1;
}

/* The execve system call, without the APE loader and sh of Cosmopolitan's
 * execve(): it returns on each error. From
 * libc/calls/syscall-sysv.internal.h. */
int __sys_execve(const char *path, char *const argv[], char *const envp[]);

/* On Linux without Landlock, the programs that erl_child_setup can start
 * (exec_prepare()): the real path of each file, and each directory with
 * all that is in it. Landlock gives these paths "x" (apply_allow()). An
 * empty list: erl_child_setup starts each program. */
static struct arglist exec_files, exec_dirs;
static int exec_check;

/* 1 when erl_child_setup can start the file of path. Also 1 when the
 * file has no real path: then execve() gives the error, as with Landlock
 * (for example ENOENT). */
static int exec_allowed(const char *path)
{
    char real[PATH_MAX];
    size_t n;
    int i;

    if (!exec_check || !realpath(path, real))
        return 1;
    for (i = 0; i < exec_files.n; i++)
        if (strcmp(real, exec_files.v[i]) == 0)
            return 1;
    for (i = 0; i < exec_dirs.n; i++) {
        n = strlen(exec_dirs.v[i]);
        if (strncmp(real, exec_dirs.v[i], n) == 0 && (real[n] == '/' || real[n] == '\0'))
            return 1;
    }
    return 0;
}

/* execve() for the files that BEAM.com starts: an APE file starts with
 * the loader of this process when a loader runs it (see above). When the
 * kernel cannot start the loader, it is Cosmopolitan's execve(), as
 * before. On Linux without Landlock, a file that is not in the list of
 * --allow-run gives EACCES, as with Landlock. Returns only on error. */
static int ape_execve(const char *path, char *const argv[], char *const envp[]);

int beam_com_execve(const char *path, char *const argv[], char *const envp[])
{
    if (!exec_allowed(path)) {
        errno = EACCES;
        return -1;
    }
    return ape_execve(path, argv, envp);
}

/* beam_com_execve() without the check of --allow-run: for a program of
 * the zip, zip_exec() checks its /zip path. */
static int ape_execve(const char *path, char *const argv[], char *const envp[])
{
    extern char **environ;
    char loader[4096];
    const char *file;
    struct arglist args = {0};
    int i;

    if (!envp)
        envp = environ;
    if (ape_loader(loader, sizeof(loader)) && is_ape_file(path)) {
        file = *loader ? loader : "/proc/self/exe";
        push(&args, *loader ? loader : "ape");
        push(&args, "-");
        push(&args, (char *)path);
        for (i = 0; argv[i]; i++)
            push(&args, argv[i]);
        verbose("beam.com: starting %s with the APE loader %s\n", path, file);
        __sys_execve(file, args.v, envp);
    }
    return execve(path, argv, envp);
}

/*
 * --- Sandbox: the permissions of --allow-* -----------------------------
 *
 * A program can give up what it does not need. The permissions are those
 * of Deno (beam.com build --allow-read, --allow-write, --allow-net,
 * --allow-run, --allow-all), one on each line of /zip/.allow:
 *
 *   read, read=PATH,...     read all files, or only these
 *   write, write=PATH,...   write (and create) all files, or only these
 *   net                     sockets and DNS
 *   net=HOST,...            sockets and DNS for these hosts only
 *                           (c_src/cosmo/beam_com_net.c)
 *   run, run=PROGRAM,...    start all programs (ports), or only these
 *   all                     no sandbox
 *
 * With permissions, the program can do only what they allow. BEAM_COM_ALLOW
 * (the same words, separated by ";") gives permissions to a program that
 * has none in its file, to try a sandbox without a new build; the
 * environment never changes the permissions of the file.
 *
 * They are applied with the pledge() (system calls) and unveil() (paths)
 * of Cosmopolitan, here, before ERTS starts its threads: on Linux,
 * seccomp (pledge) and Landlock (unveil) apply to the calling thread and
 * to the threads that it starts later. On OpenBSD they apply to the
 * process. On the other systems, pledge() and unveil() do nothing.
 *
 * A forbidden system call returns EPERM (Linux), so Erlang code gets an
 * error such as {error, eperm}; a hidden path gives EACCES. OpenBSD kills
 * the process on a forbidden system call.
 *
 * The helper programs (erl_child_setup, inet_gethost) are this file,
 * executed again. On Linux they keep the rules of their parent (and the
 * seccomp filter of unveil() forbids a second Landlock ruleset), so they
 * do not apply them again. On OpenBSD the rules end at exec, so the
 * helpers apply them; errors are not fatal there: a helper cannot get
 * more than its parent has.
 */
static char *join(const char *a, const char *b, const char *c);
static char *cert_file(void);

struct allow {
    int all, net, run;
    int read_all, write_all, run_all, net_all;
    struct arglist read, write, programs, hosts;
};

/* The text of the permissions of read_allow(): the words, each with a
 * ";" after it. */
static char *allow_text;

static void sandbox_error(int helper, const char *what, const char *arg)
{
    if (helper)
        return;
    fprintf(stderr, "beam.com: %s %s: %s\n", what, arg, strerror(errno));
    beam_com_exit(127, 1);
}

/* 1 when beam_com_fs.c checks the paths: on Windows, where unveil()
 * does nothing, and with BEAM_COM_WINDOWS_SANDBOX=1 for the tests. Each
 * path of unveil() is a rule of the check too: "r" reads, "w" and "c"
 * write ("x" alone gives no rule). */
static int sandbox_fs;
/* 1 on macOS, for the profile of Seatbelt (beam_com_seatbelt.c), which
 * gets each path of unveil() too. */
static int sandbox_mac;
/* 1 when the permissions come from BEAM_COM_ALLOW, not from the file. */
static int sandbox_from_env;

static void sandbox_fs_allow(const char *path, const char *permissions)
{
    if (sandbox_mac && path)
        beam_com_seatbelt_allow(path, permissions);
    if (sandbox_fs && path && (strchr(permissions, 'r') || strchr(permissions, 'w') ||
                               strchr(permissions, 'c')))
        beam_com_fs_allow(path, strchr(permissions, 'w') || strchr(permissions, 'c'));
}

static void sandbox_unveil(int helper, const char *path,
                           const char *permissions)
{
    sandbox_fs_allow(path, permissions);
    if (unveil(path, permissions) == -1)
        sandbox_error(helper, "unveil", path);
}

/* A path that may not exist (unveil() fails with ENOENT for it): it is
 * left out. unveil() needs a path that exists; to create files, the
 * program needs their directory. */
static void sandbox_unveil_optional(int helper, const char *path,
                                    const char *permissions)
{
    sandbox_fs_allow(path, permissions);
    if (path && unveil(path, permissions) == -1 && errno != ENOENT)
        sandbox_error(helper, "unveil", path);
}

/* The APE loader that Cosmopolitan's execve() uses to start an APE file
 * on Linux, when the kernel cannot (see libc/proc/execve-sysv.c), and the
 * loader that runs this process (beam_com_execve() starts APE files with
 * it). */
static void sandbox_unveil_loader(int helper)
{
    const char *home = getenv("HOME");
    char loader[4096];

    if (ape_loader(loader, sizeof(loader)) && *loader)
        sandbox_unveil_optional(helper, loader, "rx");

    sandbox_unveil_optional(helper, "/usr/bin/ape", "rx");
    sandbox_unveil_optional(helper,
                            join(__get_tmpdir(), "/.ape-", APE_VERSION_STR), "rx");
    if (home)
        sandbox_unveil_optional(helper, join(home, "/.ape-", APE_VERSION_STR), "rx");
}

/* A program of --allow-run, by path, or by name in PATH (as a port
 * finds it with os:find_executable/1). NULL when it is nowhere. */
static char *find_program(const char *name)
{
    const char *path = getenv("PATH");
    char *copy, *dir, *save, *file;

    if (strchr(name, '/'))
        return strdup(name);
    if (!path)
        return NULL;
    copy = strdup(path);
    for (dir = strtok_r(copy, ":", &save); dir; dir = strtok_r(NULL, ":", &save)) {
        file = join(*dir ? dir : ".", "/", name);
        if (access(file, X_OK) == 0)
            return file;
        free(file);
    }
    return NULL;
}

static void allow_list(char *value, struct arglist *out)
{
    char *item, *save;

    for (item = strtok_r(value, ",", &save); item; item = strtok_r(NULL, ",", &save))
        push(out, strdup(item));
}

/* One permission: "read", "read=/etc,/srv", "net", ... */
static void allow_parse(int helper, struct allow *a, char *word)
{
    char *value = strchr(word, '=');

    while (*word == ' ' || *word == '\t')
        word++;
    if (value)
        *value++ = '\0';
    if (strcmp(word, "all") == 0 && !value)
        a->all = 1;
    else if (strcmp(word, "net") == 0) {
        a->net = 1;
        value ? allow_list(value, &a->hosts) : (void)(a->net_all = 1);
    }
    else if (strcmp(word, "read") == 0)
        value ? allow_list(value, &a->read) : (void)(a->read_all = 1);
    else if (strcmp(word, "write") == 0)
        value ? allow_list(value, &a->write) : (void)(a->write_all = 1);
    else if (strcmp(word, "run") == 0) {
        a->run = 1;
        value ? allow_list(value, &a->programs) : (void)(a->run_all = 1);
    } else if (!helper) {
        fprintf(stderr, "beam.com: unknown permission %s (read, write, net, "
                        "run or all)\n", word);
        beam_com_exit(127, 1);
    }
}

/* ERTS needs "stdio rpath" to start: without them, it waits forever
 * (seen on Linux). Threads are part of "stdio". unveil limits which files
 * "rpath" can read. The JIT needs "prot_exec" for the memory of its
 * code, and "cpath wpath" for shm_open(), which makes the file of its two
 * views (W^X): without them, asmjit maps its code writable and executable
 * (seen in the jit_maps check). unveil limits writes to the directory of
 * shm_open() and the paths of --allow-write. */
#ifdef BEAMASM
#define BEAM_COM_BASE_PROMISES "stdio rpath prot_exec cpath wpath "
#else
#define BEAM_COM_BASE_PROMISES "stdio rpath "
#endif

/* --allow-net=HOST,...: the list, and the resolver and the ports of
 * beam_com_net.c. Before the first unveil(): the seccomp filter of the
 * commit of unveil() forbids a second Landlock ruleset. */
static int net_prepare(int helper, struct allow *a, int from_env)
{
    char error[512];
    const char *step;
    int i;

    if (helper || !a->hosts.n || a->net_all)
        return 0;
    for (i = 0; i < a->hosts.n; i++)
        if (beam_com_net_rule(a->hosts.v[i], error, sizeof(error))) {
            fprintf(stderr, "beam.com: --allow-net: %s\n", error);
            beam_com_exit(127, 1);
        }
    if ((step = beam_com_net_prepare(from_env)))
        sandbox_error(helper, "--allow-net:", step);
    return 1;
}

/* After pledge(): the threads of the resolver keep the sandbox. */
static void net_start(int helper, int hosts)
{
    const char *step;

    if (hosts && (step = beam_com_net_start()))
        sandbox_error(helper, "--allow-net:", step);
}

/*
 * No new process on Windows (no permission run): a job object with
 * JOB_OBJECT_LIMIT_ACTIVE_PROCESS and a limit of one process. The limit
 * is in the kernel, also for native code: CreateProcess() fails. The
 * job cannot end, and a process cannot leave it (no BREAKAWAY_OK).
 * kernel32.dll is loaded already; the functions have the calling
 * convention BEAM_COM_NT_ABI.
 */
struct nt_job_basic_limits {
    int64_t PerProcessUserTimeLimit;
    int64_t PerJobUserTimeLimit;
    uint32_t LimitFlags;
    uintptr_t MinimumWorkingSetSize;
    uintptr_t MaximumWorkingSetSize;
    uint32_t ActiveProcessLimit;
    uintptr_t Affinity;
    uint32_t PriorityClass;
    uint32_t SchedulingClass;
};
#define NT_JOB_BASIC_LIMIT_INFORMATION 2
#define NT_JOB_LIMIT_ACTIVE_PROCESS 0x8u

typedef int64_t(BEAM_COM_NT_ABI *nt_CreateJobObjectW)(void *attributes,
                                                                    const char16_t *name);
typedef int(BEAM_COM_NT_ABI *nt_SetInformationJobObject)(int64_t job, int info_class,
                                                                    void *info, uint32_t size);
typedef int(BEAM_COM_NT_ABI *nt_AssignProcessToJobObject)(int64_t job,
                                                                     int64_t process);

/* Gives NULL, or the step that failed. */
static const char *windows_no_process(void)
{
    struct nt_job_basic_limits limits = {0};
    nt_CreateJobObjectW create_job;
    nt_SetInformationJobObject set_info;
    nt_AssignProcessToJobObject assign;
    int64_t kernel32, job;

    if (!(kernel32 = LoadLibrary(u"kernel32.dll")))
        return "LoadLibrary";
    create_job = (nt_CreateJobObjectW)GetProcAddress(kernel32, "CreateJobObjectW");
    set_info = (nt_SetInformationJobObject)GetProcAddress(kernel32, "SetInformationJobObject");
    assign = (nt_AssignProcessToJobObject)GetProcAddress(kernel32, "AssignProcessToJobObject");
    if (!create_job || !set_info || !assign)
        return "GetProcAddress";
    if (!(job = create_job(NULL, NULL)))
        return "CreateJobObjectW";
    limits.LimitFlags = NT_JOB_LIMIT_ACTIVE_PROCESS;
    limits.ActiveProcessLimit = 1;
    if (!set_info(job, NT_JOB_BASIC_LIMIT_INFORMATION, &limits, sizeof(limits)))
        return "SetInformationJobObject";
    /* -1: the pseudo handle of this process (GetCurrentProcess()). */
    if (!assign(job, -1))
        return "AssignProcessToJobObject";
    return NULL;
}

/* The parts of the sandbox that pledge() and unveil() have on Linux and
 * OpenBSD. On macOS, the profile of Seatbelt. On Windows, the check of
 * the paths (the rules of sandbox_unveil()), no network without net, and
 * no new process without run. With BEAM_COM_WINDOWS_SANDBOX=1, the two
 * first parts of Windows also on Linux, for the tests. */
static void sandbox_windows(int helper, struct allow *a)
{
    char buf[512];
    const char *hosts, *step;

    if (sandbox_mac) {
        beam_com_seatbelt_net(a->net);
        /* The program file and its permissions: a new VM of erl mode
         * with the same ones goes on in the profile of its parent. */
        beam_com_seatbelt_identity(join(GetProgramExecutableName(), "\n",
                                        allow_text ? allow_text : ""));
        /* For the tests: the parts of the profile to leave out, to find
         * the part that stops a program. Only with BEAM_COM_ALLOW: the
         * permissions of a file never change. */
        if (sandbox_from_env && getenv("BEAM_COM_SEATBELT_OMIT"))
            beam_com_seatbelt_omit(getenv("BEAM_COM_SEATBELT_OMIT"));
        if ((step = beam_com_seatbelt_apply())) {
            fprintf(stderr, "beam.com: the sandbox of macOS: %s\n", step);
            beam_com_exit(127, 1);
        }
        verbose("%s", IsXnuSilicon() ? "beam.com: the sandbox of macOS (Seatbelt) is on\n"
                                     : "beam.com: no sandbox on macOS x86_64\n");
    }
    if (!sandbox_fs)
        return;
    if (a->net && beam_com_is_windows() && (hosts = GetHostsTxtPath(buf, sizeof(buf))))
        beam_com_fs_allow(hosts, 0);
    beam_com_fs_policy();
    if (!a->net)
        beam_com_net_deny();
    if (!a->run && beam_com_is_windows()) {
        if ((step = windows_no_process())) {
            if (!helper)
                fprintf(stderr, "beam.com: the job object of Windows: %s: error %u\n", step,
                        (unsigned)GetLastError());
            beam_com_exit(127, 1);
        }
        verbose("beam.com: no permission run: a job object of one process\n");
    }
}

/* The ABI version of Landlock of the kernel of Linux, or 0 when the
 * kernel has no Landlock. The unveil() of Cosmopolitan uses Landlock on
 * Linux. Without it, unveil() does nothing and returns 0, so the paths
 * have no limit (issue 171). BEAM_COM_NO_LANDLOCK=1 acts as a kernel
 * without Landlock, for the tests, only with BEAM_COM_ALLOW. */
static int landlock_abi(int from_env)
{
    const char *no = getenv("BEAM_COM_NO_LANDLOCK");
    int abi;

    if (from_env && no && strcmp(no, "1") == 0)
        return 0;
    abi = landlock_create_ruleset(NULL, 0, LANDLOCK_CREATE_RULESET_VERSION);
    return abi > 0 ? abi : 0;
}

/* On Linux, when the permissions limit the paths and the kernel has no
 * Landlock: the check of the paths of the sandbox of Windows
 * (beam_com_fs.c) in the calls of the C library, and a warning. That
 * check is weaker than Landlock: native code that makes its own system
 * calls, the helper programs and the programs of --allow-run do not go
 * through it. Before the first unveil(), which gives each path to the
 * check, and before pledge(). */
static void landlock_check(int helper, struct allow *a, int from_env)
{
    int abi;

    if (helper || !IsLinux())
        return;
    if (a->read_all && a->write_all && (a->run_all || !a->programs.n))
        return;
    abi = landlock_abi(from_env);
    if (!abi) {
        sandbox_fs = 1;
        /* For exec_prepare() in erl_child_setup, which starts with the
         * environment of this process. The variable only turns the check
         * on: without it, Landlock limits the programs. */
        if (a->programs.n && !a->run_all)
            setenv("BEAM_COM_RUN_CHECK", "1", 1);
        fprintf(stderr, "beam.com: warning: the kernel has no Landlock, so beam.com checks "
                        "the paths only in the calls of the C library: native code and the "
                        "programs of --allow-run are not limited\n");
    } else {
        verbose("beam.com: the sandbox of Linux: Landlock ABI %d\n", abi);
    }
}

static void zip_prepare(int helper, struct allow *a);

static void apply_allow(int helper, struct allow *a, int from_env)
{
    static const char *libs[] = {"/lib", "/lib64", "/usr/lib", "/usr/lib64",
                                 "/usr/local/lib", "/usr/libexec"};
    static const char *net_files[] = {
        "/etc/resolv.conf", "/etc/hosts", "/etc/services", "/etc/protocols",
        /* The certificates of the OS, for public_key:cacerts_get(). */
        "/etc/ssl", "/etc/pki", "/usr/local/share/certs", "/usr/share/ca-certificates"};
    char promises[256];
    /* Before the first unveil(): on OpenBSD, that call already hides the
     * other paths (Landlock hides them only at the commit). */
    char *certs = a->net ? cert_file() : NULL;
    int hosts = net_prepare(helper, a, from_env);
    size_t k;
    int i;

    sandbox_mac = !helper && IsXnu();
    sandbox_from_env = from_env;
    sandbox_fs = !helper && (beam_com_is_windows() ||
                             (from_env && getenv("BEAM_COM_WINDOWS_SANDBOX") &&
                              strcmp(getenv("BEAM_COM_WINDOWS_SANDBOX"), "1") == 0));
    landlock_check(helper, a, from_env);

    /* BEAM.com executes its own file again for the helper programs,
     * and ERTS opens /dev/null at start. */
    sandbox_unveil(helper, GetProgramExecutableName(), "rx");
    sandbox_unveil(helper, "/dev/null", "rw");
    sandbox_unveil(helper, "/dev/urandom", "r");
    sandbox_unveil_loader(helper);
#ifdef BEAMASM
    /* The JIT maps its code two times (W^X) with shm_open(), whose
     * file Cosmopolitan makes in /dev/shm on Linux, else in /tmp
     * (libc/calls/shm_path_np.c). Without it, asmjit maps the code
     * writable and executable, which OpenBSD refuses: "Cannot
     * allocate executable memory". */
    sandbox_unveil(helper, IsLinux() && access("/dev/shm", F_OK) == 0 ? "/dev/shm" : "/tmp",
                   "rwc");
#endif
    if (a->read_all)
        sandbox_unveil(helper, "/", "r");
    for (i = 0; i < a->read.n; i++)
        sandbox_unveil_optional(helper, a->read.v[i], "r");
    if (a->write_all)
        sandbox_unveil(helper, "/", "rwc");
    for (i = 0; i < a->write.n; i++)
        sandbox_unveil_optional(helper, a->write.v[i], "rwc");
    if (a->net) {
        for (k = 0; k < sizeof(net_files) / sizeof(net_files[0]); k++)
            sandbox_unveil_optional(helper, net_files[k], "r");
        /* The file of SSL_CERT_FILE (see cert_file()). */
        sandbox_unveil_optional(helper, certs, "r");
    }
    if (a->run_all)
        sandbox_unveil(helper, "/", "rx");
    if (a->programs.n) {
        /* The dynamic loader and the libraries of the programs. */
        for (k = 0; k < sizeof(libs) / sizeof(libs[0]); k++)
            sandbox_unveil_optional(helper, libs[k], "rx");
        sandbox_unveil_optional(helper, "/etc/ld.so.cache", "r");
        for (i = 0; i < a->programs.n; i++)
            sandbox_unveil_optional(helper, find_program(a->programs.v[i]), "rx");
    }
    /* The copies of the programs of the zip that --allow-run allows. */
    zip_prepare(helper, a);
    sandbox_windows(helper, a);
    if (unveil(NULL, NULL) == -1)
        sandbox_error(helper, "unveil", "(commit)");

    /* OpenBSD stops ERTS under any pledge() that BEAM.com has tried
     * (SIGABRT at the start, also for the interpreter), and it stops the
     * process on a forbidden system call instead of returning an error.
     * There the sandbox is unveil() only (the paths). */
    if (IsOpenbsd()) {
        net_start(helper, hosts);
        return;
    }
    snprintf(promises, sizeof(promises), "%s%s%s%s", BEAM_COM_BASE_PROMISES,
             a->write_all || a->write.n ? "wpath cpath fattr flock " : "",
             /* A Unix socket too, as in the profile of macOS (#172):
              * for example systemd (NOTIFY_SOCKET) and PostgreSQL. */
             a->net ? "inet unix dns " : "",
             /* erl_child_setup gets the descriptors of a port over a
              * socket (SCM_RIGHTS). "unveil": the system calls of
              * Landlock, for a program that starts its own file (erl
              * mode) or another beam.com program, which makes its own
              * sandbox. A new Landlock ruleset only removes rights, and
              * the rules of this process stay. Without it, the child
              * got EPERM from Landlock, printed "the kernel has no
              * Landlock", and stopped at its first unveil(). */
             a->run ? "proc exec sendfd recvfd unveil " : "");
    if (pledge(promises, NULL) == -1)
        sandbox_error(helper, "pledge", promises);
    net_start(helper, hosts);

    /* Without "proc exec", ERTS cannot start its port programs, and the
     * native name resolver is one: kernel halts when it cannot start it.
     * Kernel uses its own DNS client instead (as on Windows). */
    if (!a->run && !getenv("ERL_INETRC"))
        setenv("ERL_INETRC", BEAM_COM_BINDIR "/sandbox.inetrc", 1);
}

/* The permissions: the file BEAM_COM_ALLOW of the zip, else the
 * variable BEAM_COM_ALLOW (from_env gets 1). 0 when there are none. */
static int read_allow(int helper, struct allow *a, int *from_env)
{
    struct arglist words = {0};
    char *env, *copy, *word, *save;
    int i;

    *from_env = 0;
    if (!read_lines(BEAM_COM_ALLOW, &words) && (env = getenv("BEAM_COM_ALLOW")) && *env) {
        *from_env = 1;
        copy = strdup(env);
        for (word = strtok_r(copy, ";\n", &save); word; word = strtok_r(NULL, ";\n", &save))
            push(&words, word);
    }
    allow_text = strdup("");
    for (i = 0; i < words.n; i++)
        allow_text = join(allow_text, words.v[i], ";");
    for (i = 0; i < words.n; i++)
        allow_parse(helper, a, words.v[i]);
    return words.n > 0;
}

static void zip_rules_set(struct allow *a, int on);

static void apply_sandbox(int helper)
{
    struct allow a = {0};
    int from_env, on;

    if (helper && IsLinux())
        return;
    __pledge_mode = PLEDGE_PENALTY_RETURN_EPERM;

    on = read_allow(helper, &a, &from_env) && !a.all;
    zip_rules_set(&a, on);
    if (on)
        apply_allow(helper, &a, from_env);
}

/*
 * --- The programs of the zip ------------------------------------------
 *
 * A path of the zip that is not a helper (beam_com_zip_helper()) and
 * names a regular file with an execute bit is a program of the zip
 * (c_src/cosmo/beam_com_zipexec.c). In a sandbox (permissions that are
 * not "all"), it runs only when --allow-run has no list, or when the list
 * names its /zip path or a /zip directory that has it. The check uses the
 * /zip path, on each system. There it runs only from its copy in the
 * cache, never from a memfd: Landlock does not see a memfd, so a memfd
 * would run a program that the rules of the paths do not name. The VM
 * makes the copies at its start, before the sandbox (zip_prepare()), and
 * the rules of the paths name each copy ("rx").
 */
static int zip_rules_known, zip_sandbox, zip_run_all;
static struct arglist zip_run;

static void zip_rules_set(struct allow *a, int on)
{
    char path[PATH_MAX];
    int i;

    zip_rules_known = 1;
    zip_sandbox = on;
    zip_run_all = on && a->run_all;
    for (i = 0; on && i < a->programs.n; i++)
        if (beam_com_zip_path(a->programs.v[i], path, sizeof(path)) == 0)
            push(&zip_run, strdup(path));
}

/* The rules in erl_child_setup on Linux, which keeps the sandbox of the
 * VM and does not read the permissions (apply_sandbox()). */
static void zip_rules(void)
{
    struct allow a = {0};
    char *text = allow_text;
    int from_env, on;

    if (zip_rules_known)
        return;
    on = read_allow(1, &a, &from_env) && !a.all;
    allow_text = text;
    zip_rules_set(&a, on);
}

/* erl_child_setup: a relative BEAM_COM_CACHE names a directory of the
 * directory of the VM, as for beam_com_script. The child of a port
 * changes its directory before it makes the copy (zip_file()). */
static void zip_cache_absolute(void)
{
    const char *cache = getenv("BEAM_COM_CACHE");
    char cwd[PATH_MAX];

    if (cache && *cache && *cache != '/' && getcwd(cwd, sizeof(cwd)))
        setenv("BEAM_COM_CACHE", join(cwd, "/", cache), 1);
}

/* 1 when the rules allow the program of the zip PATH (a clean path). */
static int zip_allowed(const char *path)
{
    size_t n;
    int i;

    if (!zip_sandbox || zip_run_all)
        return 1;
    for (i = 0; i < zip_run.n; i++) {
        n = strlen(zip_run.v[i]);
        if (strncmp(path, zip_run.v[i], n) == 0 && (path[n] == '\0' || path[n] == '/'))
            return 1;
    }
    return 0;
}

static void zip_prepare_one(const char *path, void *arg)
{
    char file[PATH_MAX], msg[PATH_MAX + 256];
    int helper = *(int *)arg;

    if (beam_com_zip_cache(path, 1, file, sizeof(file), msg, sizeof(msg))) {
        if (!helper)
            fprintf(stderr, "beam.com: warning: --allow-run: %s\n", msg);
        return;
    }
    if (!helper)
        verbose("beam.com: --allow-run: %s is %s\n", path, file);
    sandbox_unveil_optional(helper, file, "rx");
}

/* At the start of the VM, before the sandbox: the copy of each program of
 * the zip that the rules allow. On OpenBSD, erl_child_setup gives the
 * copies to its own unveil() too: there the rules end at exec. */
static void zip_prepare(int helper, struct allow *a)
{
    char path[PATH_MAX];
    struct stat st;
    int i;

    if (helper && !IsOpenbsd())
        return;
    if (a->run_all) {
        beam_com_zip_walk(BEAM_COM_ROOT, zip_prepare_one, &helper);
        return;
    }
    for (i = 0; i < a->programs.n; i++) {
        if (beam_com_zip_path(a->programs.v[i], path, sizeof(path)) != 0 ||
            stat(path, &st) != 0)
            continue;
        if (S_ISDIR(st.st_mode))
            beam_com_zip_walk(path, zip_prepare_one, &helper);
        else if (!beam_com_zip_helper(path) && beam_com_zip_program(path) == 0)
            zip_prepare_one(path, &helper);
    }
}

/* The checks of the program of the zip CMD: its clean path in PATH, and 0,
 * or an errno value (with a text on stderr for a refusal). */
static int zip_check(const char *cmd, char *path, size_t size)
{
    int err;

    if ((err = beam_com_zip_path(cmd, path, size)) || (err = beam_com_zip_program(path)))
        return err;
    zip_rules();
    if (!zip_allowed(path)) {
        fprintf(stderr, "beam.com: %s: --allow-run does not name this program\n", path);
        return EACCES;
    }
    return 0;
}

/* The copy of the program of the zip PATH (a clean path) in FILE. In a
 * sandbox, the copy must exist already (zip_prepare()). */
static int zip_file(const char *path, char *file, size_t size)
{
    char msg[PATH_MAX + 256];
    int err;

    if ((err = beam_com_zip_cache(path, !zip_sandbox, file, size, msg, sizeof(msg)))) {
        fprintf(stderr, "beam.com: %s\n", msg);
        return err;
    }
    verbose("beam.com: %s runs from %s\n", path, file);
    return 0;
}

/* Executes the program of the zip CMD. On Linux, from a memfd, unless
 * BEAM_COM_MEMFD=0, a sandbox, or a file that is not ELF; when the memfd
 * does not work, from its copy. Returns only on error. */
static int zip_exec(const char *cmd, char *const argv[], char *const envp[])
{
    extern char **environ;
    char path[PATH_MAX], file[PATH_MAX], proc[32];
    const char *memfd = getenv("BEAM_COM_MEMFD");
    int err, fd;

    if (!envp)
        envp = environ;
    if ((err = zip_check(cmd, path, sizeof(path)))) {
        errno = err;
        return -1;
    }
    if (IsLinux() && !zip_sandbox && !(memfd && strcmp(memfd, "0") == 0) &&
        (fd = beam_com_zip_memfd(path)) >= 0) {
        verbose("beam.com: %s runs from a memfd\n", path);
        /* Not fexecve(): Cosmopolitan reads an ELF file with FD_CLOEXEC
         * as an APE file, and fails with ENOEXEC (docs/UPSTREAM.md, C56). */
        snprintf(proc, sizeof(proc), "/proc/self/fd/%d", fd);
        __sys_execve(proc, argv, envp);
        err = errno;
        close(fd);
        verbose("beam.com: %s: the memfd does not start (%s)\n", path, strerror(err));
    }
    if ((err = zip_file(path, file, sizeof(file)))) {
        errno = err;
        return -1;
    }
    return ape_execve(file, argv, envp);
}

/* A path of the list of exec_allowed(), by its real path. */
static void exec_add(const char *path)
{
    char real[PATH_MAX];
    struct stat st;

    if (!path || !realpath(path, real) || stat(real, &st) == -1)
        return;
    push(S_ISDIR(st.st_mode) ? &exec_dirs : &exec_files, strdup(real));
}

/*
 * erl_child_setup on Linux, when the kernel has no Landlock and
 * --allow-run has a list: the paths that Landlock would give "x" in
 * apply_allow(). Without Landlock, nothing else limits the programs
 * that erl_child_setup starts (the helpers keep the seccomp filter of
 * the VM, which allows exec with --allow-run). The programs that it
 * starts still have no limits of the paths. The list comes from PATH
 * when erl_child_setup starts, which is when the VM starts.
 * landlock_check() of the VM sets BEAM_COM_RUN_CHECK=1: the seccomp
 * filter of the VM can refuse a probe of Landlock in the helper.
 */
static void exec_prepare(void)
{
    static const char *libs[] = {"/lib", "/lib64", "/usr/lib", "/usr/lib64",
                                 "/usr/local/lib", "/usr/libexec"};
    const char *on = getenv("BEAM_COM_RUN_CHECK"), *home = getenv("HOME");
    struct allow a = {0};
    char loader[4096];
    size_t k;
    int i, from_env;

    if (!IsLinux() || !on || strcmp(on, "1") != 0 || !read_allow(1, &a, &from_env) ||
        a.all || a.run_all || !a.programs.n)
        return;
    exec_add(GetProgramExecutableName());
    if (ape_loader(loader, sizeof(loader)) && *loader)
        exec_add(loader);
    exec_add("/usr/bin/ape");
    exec_add(join(__get_tmpdir(), "/.ape-", APE_VERSION_STR));
    if (home)
        exec_add(join(home, "/.ape-", APE_VERSION_STR));
    for (k = 0; k < sizeof(libs) / sizeof(libs[0]); k++)
        exec_add(libs[k]);
    for (i = 0; i < a.programs.n; i++)
        exec_add(find_program(a.programs.v[i]));
    exec_check = 1;
}

/* execle() of erl_child_setup (a port of {spawn, Command} starts the
 * shell): beam_com_execve() with the arguments of execle(). See
 * c_src/cosmo/beam_com_child_setup.c. Returns only on error. */
int beam_com_execle(const char *path, const char *arg, ...)
{
    struct arglist args = {0};
    char *const *envp;
    const char *word;
    va_list ap;

    push(&args, (char *)arg);
    va_start(ap, arg);
    while ((word = va_arg(ap, const char *)))
        push(&args, (char *)word);
    envp = va_arg(ap, char *const *);
    va_end(ap);
    return beam_com_execve(path, args.v, envp);
}

static int file_exists(const char *path)
{
    FILE *f = fopen(path, "r");
    if (!f)
        return 0;
    fclose(f);
    return 1;
}

/*
 * The tools: "escript", "rebar3" (a custom build with REBAR3=1: the
 * escript bin/rebar3 in the zip), and the tools of Elixir: "mix", "iex",
 * "elixir" and "elixirc", also with .com or .exe (mix.com is this file
 * under the name of the tool). NULL for another name.
 */
static const char *elixir_tool(const char *name)
{
    static const char *tools[] = {"mix", "iex", "elixir", "elixirc", "escript", "rebar3"};
    size_t i, n;

    for (i = 0; i < sizeof(tools) / sizeof(tools[0]); i++) {
        n = strlen(tools[i]);
        if (strncmp(name, tools[i], n) == 0 &&
            (name[n] == '\0' || strcmp(name + n, ".exe") == 0 ||
             strcmp(name + n, ".com") == 0))
            return tools[i];
    }
    return NULL;
}

/*
 * The emulator flags of an escript: a "%%!" line among its first three
 * lines (after "#!" and "%% coding: ..."), as the escript program of OTP
 * reads them. For example "+S 1", or "-escript main MODULE".
 */
static void escript_flags(const char *path, struct arglist *out)
{
    FILE *f = fopen(path, "rb");
    char line[4096], *word, *save;
    int n;

    if (!f)
        return;
    for (n = 0; n < 3 && fgets(line, sizeof(line), f); n++) {
        if (strncmp(line, "%%!", 3) == 0) {
            for (word = strtok_r(line + 3, " \t\r\n", &save); word;
                 word = strtok_r(NULL, " \t\r\n", &save))
                push(out, strdup(word));
            break;
        }
    }
    fclose(f);
}

/* mkdir -p */
static void make_dirs(char *path)
{
    char *p;

    for (p = path + 1; *p; p++) {
        if (*p == '/') {
            *p = '\0';
            mkdir(path, 0755);
            *p = '/';
        }
    }
    mkdir(path, 0755);
}

/* The APE loader on NetBSD: 1 and its path in buf, the first one of the
 * files where execve() of Cosmopolitan looks for it (docs/PLATFORMS.md). */
static int netbsd_loader(char *buf, size_t size)
{
    static const char *const files[][2] = {{NULL, "/usr/bin/ape"}, {"HOME", "/.ape-1.10"},
                                           {"TMPDIR", "/.ape-1.10"}};
    size_t i;

    if (!IsNetbsd())
        return 0;
    for (i = 0; i < sizeof(files) / sizeof(files[0]); i++) {
        const char *dir = files[i][0] ? getenv(files[i][0]) : "";

        if (dir && snprintf(buf, size, "%s%s", dir, files[i][1]) < (int)size && *buf == '/' &&
            access(buf, X_OK) == 0)
            return 1;
    }
    return 0;
}

/*
 * A program of this file in the cache of BEAM.com (BEAM_COM_CACHE, else
 * the user cache, as beam_com_script), in its directory bin:
 *
 *   - Linux, FreeBSD and OpenBSD: a link NAME to this file.
 *   - NetBSD: a script as below, with the APE loader that execve() of
 *     Cosmopolitan uses (netbsd_loader()). The kernel cannot start an APE
 *     file, and sh of NetBSD stops at its first NUL byte.
 *   - Linux, when an APE loader runs this file (see ape_loader()): a
 *     script NAME that runs this file with that loader and
 *     BEAM_COM_PROGRAM=NAME. Programs such as file_system run it with
 *     "sh -c", and the kernel must not see the APE file (on WSL it gives
 *     it to Windows).
 *   - macOS: a script NAME that runs this file with BEAM_COM_PROGRAM=NAME
 *     (the name of a link can be lost when the APE loader starts the
 *     file).
 *
 * Sub is "" or a subdirectory of bin ("/path"), for a directory that
 * holds only this program. Returns the path of the program, or NULL
 * (also on Windows).
 */
static char *cache_program_in(const char *sub, const char *name)
{
    const char *cache = getenv("BEAM_COM_CACHE"), *xdg = getenv("XDG_CACHE_HOME"),
               *home = getenv("HOME"), *exe = GetProgramExecutableName();
    char *dir, *link, *tmp, *script = NULL, target[4096], loader[4096];
    ssize_t n;
    int fd, ok;

    if (beam_com_is_windows() || !exe || *exe != '/' || strchr(exe, '\''))
        return NULL;
    if (cache && *cache)
        dir = join(cache, "/bin", sub);
    else if (xdg && *xdg)
        dir = join(xdg, "/beam.com/bin", sub);
    else if (home)
        dir = join(home, "/.cache/beam.com/bin", sub);
    else
        return NULL;
    make_dirs(dir);
    link = join(dir, "/", name);
    /* A new file, then rename(): two tools that start at the same time
     * do not see a missing file. */
    snprintf(target, sizeof(target), "%s.%d", link, (int)getpid());
    tmp = strdup(target);
    if (IsXnu()) {
        script = join("#!/bin/sh\nBEAM_COM_PROGRAM=", name, "");
        script = join(script, " exec '", exe);
        script = join(script, "' \"$@\"\n", "");
    } else if (((ape_loader(loader, sizeof(loader)) && *loader) ||
                netbsd_loader(loader, sizeof(loader))) &&
               !strchr(loader, '\'')) {
        script = join("#!/bin/sh\nBEAM_COM_PROGRAM=", name, "");
        script = join(script, " exec '", loader);
        script = join(script, "' - '", exe);
        script = join(script, "' ", name);
        script = join(script, " \"$@\"\n", "");
    }
    if (script) {
        fd = open(link, O_RDONLY);
        n = fd >= 0 ? read(fd, target, sizeof(target) - 1) : -1;
        if (fd >= 0)
            close(fd);
        if (n < 0 || (target[n] = '\0', strcmp(target, script) != 0)) {
            unlink(tmp);
            fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC, 0755);
            ok = fd >= 0 && write(fd, script, strlen(script)) == (ssize_t)strlen(script);
            if (fd >= 0)
                close(fd);
            if (!ok || rename(tmp, link) != 0) {
                unlink(tmp);
                return NULL;
            }
        }
    } else {
        n = readlink(link, target, sizeof(target) - 1);
        if (n < 0 || (target[n] = '\0', strcmp(target, exe) != 0)) {
            unlink(tmp);
            if (symlink(exe, tmp) != 0 || rename(tmp, link) != 0) {
                unlink(tmp);
                return NULL;
            }
        }
    }
    return link;
}

static char *cache_program(const char *name)
{
    return cache_program_in("", name);
}

static char *cache_dir(void);

/* A hard link TO of the file FROM, or a copy (another disk). An existing
 * TO stays. */
static int link_or_copy(const char *from, const char *to)
{
    char *tmp, name[32], buffer[65536];
    ssize_t n = -1;
    int in, out, ok;

    if (file_exists(to) || link(from, to) == 0 || errno == EEXIST)
        return 1;
    if ((in = open(from, O_RDONLY)) < 0)
        return 0;
    snprintf(name, sizeof(name), ".%d.tmp", (int)getpid());
    tmp = join(to, name, "");
    if ((out = open(tmp, O_WRONLY | O_CREAT | O_TRUNC, 0755)) >= 0) {
        while ((n = read(in, buffer, sizeof(buffer))) > 0)
            if (write(out, buffer, n) != n) {
                n = -1;
                break;
            }
        if (close(out) != 0)
            n = -1;
    }
    close(in);
    ok = n == 0 && rename(tmp, to) == 0;
    if (!ok)
        unlink(tmp);
    return ok || file_exists(to);
}

/* The directory of cc_links() on Windows: hard links with no suffix, which
 * make and beam_com_sh.c start. The name of the directory has the size and
 * the time of this file, so a new beam.com does not replace a program that
 * runs. */
static char *windows_cc_links(void)
{
    char *dir, *base, name[64];
    const char *const *lists[] = {beam_com_cc_names, beam_com_sh_names};
    const char *exe = GetProgramExecutableName(), *cache = cache_dir();
    struct stat st;
    size_t i, k;

    if (!cache || stat(exe, &st) != 0)
        return NULL;
    snprintf(name, sizeof(name), "/cc-%llx-%llx", (unsigned long long)st.st_size,
             (unsigned long long)st.st_mtim.tv_sec);
    dir = join(cache, "/bin", name);
    /* The last name is there: a directory of an earlier start. */
    if (file_exists(join(dir, "/true", "")))
        return dir;
    make_dirs(dir);
    base = join(dir, "/beam.com", "");
    /* make.exe: os:find_executable/1 finds only a name with a suffix. */
    if (!link_or_copy(exe, base) || !link_or_copy(base, join(dir, "/make.exe", "")))
        return NULL;
    for (i = 0; i < 2; i++)
        for (k = 0; lists[i][k]; k++)
            if (!link_or_copy(base, join(dir, "/", lists[i][k])))
                return NULL;
    return dir;
}

/*
 * elixir_make runs make (the MAKE variable, else make) in a package that
 * has C code, a NIF. The NIFs of some packages are linked into this file
 * (exqlite, bcrypt_elixir and argon2_elixir, see build.sh), so these
 * packages need no make and no C compiler. For the tools of Elixir, MAKE
 * names the program make in the cache of BEAM.com (cache_program()): this
 * file, which then runs src/beam_com/beam_com_make.erl. It does
 * nothing for these packages, and compiles the C code of the other ones
 * (beam_com_cc_make.erl).
 *
 * exqlite first downloads a compiled NIF (with cc_precompiler), unless
 * EXQLITE_USE_SYSTEM is set: then it runs make. The SQLite of this file
 * is the "system" SQLite of exqlite, so the variable is set too.
 *
 * On Windows, it is the make of cc_links(): with no BEAM_COM_CC_ARCH, that
 * name runs beam_com_make.erl too. Not when MAKE is set.
 */
static void make_link(void)
{
    char *link;

    if (getenv("MAKE"))
        return;
    if (beam_com_is_windows())
        link = (link = windows_cc_links()) ? join(link, "/make.exe", "") : NULL;
    else
        link = cache_program("make");
    if (!link)
        return;
    setenv("MAKE", link, 1);
    if (!getenv("EXQLITE_USE_SYSTEM"))
        setenv("EXQLITE_USE_SYSTEM", "1", 1);
}

/*
 * cc_links: the directory for the start of PATH of a build with a Makefile
 * (c_src/cosmo/beam_com_cc.c), in the cache of BEAM.com, with the names of
 * the tools: bin/cc. On Windows, it also has sh, mkdir, cp and others
 * (c_src/cosmo/beam_com_sh.c), and BEAM_COM_CC_SH=1 gives them on another
 * system, for the tests (bin/cc-sh). Prints the path of the directory.
 */
static int cc_links(void)
{
    const char *all = getenv("BEAM_COM_CC_SH");
    const char *sub = all && strcmp(all, "1") == 0 ? "/cc-sh" : "/cc";
    char *link = NULL;
    size_t i;

    if (beam_com_is_windows()) {
        link = windows_cc_links();
    } else {
        for (i = 0; beam_com_cc_names[i]; i++)
            if (!(link = cache_program_in(sub, beam_com_cc_names[i])))
                break;
        for (i = 0; link && strcmp(sub, "/cc") != 0 && beam_com_sh_names[i]; i++)
            if (!(link = cache_program_in(sub, beam_com_sh_names[i])))
                break;
        if (link)
            *strrchr(link, '/') = '\0';
    }
    if (!link) {
        fprintf(stderr, "beam.com: no directory for the tools of make: %s\n", strerror(errno));
        return 1;
    }
    puts(link);
    return fflush(stdout) == 0 ? 0 : 1;
}

/*
 * file_system (and so phoenix_live_reload) watches files with inotifywait
 * of inotify-tools (FILESYSTEM_FSINOTIFY_EXECUTABLE_FILE, else PATH), and
 * on macOS with mac_listener (FILESYSTEM_FSMAC_EXECUTABLE_FILE). For the
 * tools of Elixir, the variable names the program inotifywait or
 * mac_listener in the cache of BEAM.com (cache_program()), so that the
 * watcher of this file runs (c_src/cosmo/beam_com_watch.c).
 *
 * Not when the variable is set, and not on Windows (file_system has its
 * own watcher there).
 */
static void watch_link(void)
{
    const char *var = IsXnu() ? "FILESYSTEM_FSMAC_EXECUTABLE_FILE"
                              : "FILESYSTEM_FSINOTIFY_EXECUTABLE_FILE";
    char *link;

    if (!getenv(var) && (link = cache_program(IsXnu() ? "mac_listener" : "inotifywait")))
        setenv(var, link, 1);
}

/*
 * Mix runs rebar3 for the dependencies that are rebar3 projects: MIX_REBAR3
 * names the rebar3 of a custom build (REBAR3=1), this file under the name
 * rebar3 in the cache of BEAM.com. Not when MIX_REBAR3 is set.
 */
static void rebar3_link(void)
{
    char *link;

    if (getenv("MIX_REBAR3") || !file_exists(BEAM_COM_BINDIR "/rebar3") ||
        !(link = cache_program("rebar3")))
        return;
    setenv("MIX_REBAR3", link, 1);
}

/*
 * Mix runs rebar3 as an escript: its first line is "#!/usr/bin/env
 * escript". With no escript in PATH (for example in the build of Workers
 * Builds or Deno Deploy, with npx beam.com), a dependency that is a
 * rebar3 project does not compile. So the tools of Elixir put the
 * directory of the program escript in the cache of BEAM.com
 * (cache_program_in()) at the start of PATH. An escript of PATH stays.
 *
 * The directory bin/path holds only escript: the programs make and
 * inotifywait of bin must not hide the make and the inotifywait of PATH
 * (beam_com_make.erl runs the make of PATH).
 */
static void escript_link(void)
{
    const char *path = getenv("PATH");
    char *link;

    if (find_program("escript") || !(link = cache_program_in("/path", "escript")))
        return;
    *strrchr(link, '/') = '\0';
    setenv("PATH", path && *path ? join(link, ":", path) : link, 1);
}

/*
 * The flags of beam.com (src/beam_com/beam_com.erl), which are not
 * flags of erl: -h, --help, --version, "--" (the arguments of the program
 * follow), -o and -a, the sandbox (-R, -W, -N, -A, --allow-*, --deny-*),
 * --main, --tool, --extract-priv, --target, --cacerts, and the tools
 * --nif-include and --nif-modules.
 */
static int beam_com_flag(const char *arg)
{
    static const char *flags[] = {"-h", "--help", "--version", "--", "-o", "-a", "-R", "-W",
                                  "-N", "-A", "--main", "--tool", "--extract-priv", "--target",
                                  "--cacerts", "--nif-include", "--nif-modules"};
    size_t i;

    for (i = 0; i < sizeof(flags) / sizeof(flags[0]); i++)
        if (strcmp(arg, flags[i]) == 0)
            return 1;
    return starts_with(arg, "--allow-") || starts_with(arg, "--deny-");
}

/*
 * A run of beam.com ("beam.com app.erl -- ARGS"): beam_com.erl builds the
 * executable in the cache, writes its path into the file
 * BEAM_COM_RUN_FILE (set here: os:putenv/2 changes only the environment
 * of the VM), and halts. At exit, this process becomes that executable
 * (execv), with the arguments after "--": the program gets the terminal,
 * and its exit status is the one of beam.com. No port program: also on
 * Windows.
 */
static char **run_argv;
static int run_argc;
static char *run_file;

/* The directory of the cache of beam.com, or NULL: BEAM_COM_CACHE, or
 * beam.com in XDG_CACHE_HOME or LOCALAPPDATA, or HOME/.cache/beam.com. */
static char *cache_dir(void)
{
    const char *cache = getenv("BEAM_COM_CACHE"), *xdg = getenv("XDG_CACHE_HOME"),
               *local = getenv("LOCALAPPDATA"), *home = getenv("HOME");

    if (cache && *cache)
        return strdup(cache);
    if (xdg && *xdg)
        return join(xdg, "/beam.com", "");
    if (local && *local)
        return join(local, "/beam.com", "");
    if (home && *home)
        return join(home, "/.cache/beam.com", "");
    return NULL;
}

static void run_setup(void)
{
    char pid[32], *dir, *cache = cache_dir();

    if (!cache)
        return;
    dir = join(cache, "/run", "");
    free(cache);
    snprintf(pid, sizeof(pid), "%d", (int)getpid());
    run_file = join(dir, "/.exec.", pid);
    setenv("BEAM_COM_RUN_FILE", run_file, 1);
}

static void run_exec(void)
{
    char path[4096], **args;
    FILE *f;
    size_t n;
    int i;

    if (!run_file || !(f = fopen(run_file, "rb")))
        return;
    n = fread(path, 1, sizeof(path) - 1, f);
    fclose(f);
    unlink(run_file);
    path[n] = '\0';
    if (!n)
        return;
    args = calloc(run_argc + 2, sizeof(char *));
    if (!args)
        return;
    args[0] = path;
    for (i = 0; i < run_argc; i++)
        args[i + 1] = run_argv[i];
    fflush(stdout);
    fflush(stderr);
    execv(args[0], args);
    fprintf(stderr, "beam.com: %s: %s\n", args[0], strerror(errno));
    _exit(127);
}

/*
 * On Windows, execv() at the exit of the VM starts the program, but the
 * program does not run: it stops with no output. There, this process
 * starts itself again as a child (BEAM_COM_RUN_CHILD) for the build, waits
 * for it, and then becomes the program. This process does not start the
 * VM (as start_epmd()).
 */
static void run_in_child(char **argv)
{
    extern char **environ;
    struct arglist env = {0};
    int i, status;
    pid_t pid;

    for (i = 0; environ[i]; i++)
        push(&env, environ[i]);
    push(&env, "BEAM_COM_RUN_CHILD=1");
    fflush(stdout);
    fflush(stderr);
    /* posix_spawn(), not fork() and execve(): on Windows, execve() in a
     * child of fork() leaves that child as a relay. */
    errno = posix_spawn(&pid, GetProgramExecutableName(), NULL, NULL, argv, env.v);
    if (errno || waitpid(pid, &status, 0) < 0) {
        fprintf(stderr, "beam.com: %s\n", strerror(errno));
        exit(1);
    }
    if (status == 0)
        run_exec();
    if (run_file)
        unlink(run_file);
    /* The child gives Windows its exit status itself (beam_com_exit()),
     * and waitpid() gives it as it is; a POSIX wait status is larger. */
    beam_com_exit(status > 255 ? WEXITSTATUS(status) : status, 1);
}

/* make: the name of the program that make_link() makes. */
static int is_make(const char *name)
{
    return strcmp(name, "make") == 0 || strcmp(name, "make.com") == 0 ||
           strcmp(name, "make.exe") == 0;
}

/* The zip has Elixir: a directory lib/elixir-VSN (not with ELIXIR=0). */
static int zip_has_elixir(void)
{
    DIR *dir = opendir(BEAM_COM_ROOT "/lib");
    struct dirent *entry;
    int found = 0;

    if (!dir)
        return 0;
    while (!found && (entry = readdir(dir)))
        found = starts_with(entry->d_name, "elixir-");
    closedir(dir);
    return found;
}

/*
 * Some applications of Elixir (eex, ex_unit, logger and mix) once more in
 * the code path, as "/zip/bin/../lib/APP-VSN/ebin", for the tools. The
 * scripts of Elixir add the applications of Elixir in this form
 * (-elixir_root "$SCRIPT_PATH"/../lib, see elixir.erl). Before Mix
 * compiles a project or a dependency, it removes the paths of the
 * applications that the project does not need (Code.delete_paths/1),
 * but code:del_path/1 normalizes the path, so a path with ".." stays.
 * Without these paths, "mix ecto.migrate" fails when it first compiles a
 * dependency: it then starts ecto_sql, which needs eex, and eex is not
 * in the path any more.
 *
 * Not elixir and iex, which are always loaded: they have protocols, and
 * Mix consolidates the protocols of the paths that are not in the lib
 * directory of OTP (/zip/lib). Their beam files in the zip have no
 * attributes (build.sh), which the consolidation needs.
 */
static void elixir_paths(struct arglist *out)
{
    /* hex: a custom build with HEX=1 (Mix uses Hex when it is loaded). */
    static const char *apps[] = {"eex-", "ex_unit-", "logger-", "mix-", "hex-"};
    DIR *dir = opendir(BEAM_COM_ROOT "/lib");
    struct dirent *entry;
    size_t i;

    if (!dir)
        return;
    while ((entry = readdir(dir)))
        for (i = 0; i < sizeof(apps) / sizeof(apps[0]); i++)
            if (starts_with(entry->d_name, apps[i])) {
                push(out, "-pa");
                push(out, join(BEAM_COM_BINDIR "/../lib/", entry->d_name, "/ebin"));
            }
    closedir(dir);
}

static char *join(const char *a, const char *b, const char *c)
{
    size_t n = strlen(a) + strlen(b) + strlen(c) + 1;
    char *s = malloc(n);
    if (!s)
        die("malloc");
    snprintf(s, n, "%s%s%s", a, b, c);
    return s;
}

/*
 * Read a vm.args file. Arguments are separated by white space, and '#'
 * starts a comment to the end of the line. Quotes are not supported.
 */
static void read_vm_args(const char *path, struct arglist *out)
{
    FILE *f;
    char *line = NULL, *word, *save;
    size_t cap = 0;

    if (!(f = fopen(path, "r")))
        return;
    while (getline(&line, &cap, f) != -1) {
        char *hash = strchr(line, '#');
        if (hash)
            *hash = '\0';
        for (word = strtok_r(line, " \t\r\n", &save); word;
             word = strtok_r(NULL, " \t\r\n", &save))
            push(out, strdup(word));
    }
    free(line);
    fclose(f);
}

/*
 * Read /zip/releases/start_erl.data and add the arguments that boot
 * that release. Returns 0 when there is no release.
 */
static int read_release(struct arglist *out)
{
    FILE *f;
    char erts_vsn[64], rel_vsn[256];
    char *dir, *path;

    if (!(f = fopen(BEAM_COM_RELEASES "/start_erl.data", "r")))
        return 0;
    if (fscanf(f, "%63s %255s", erts_vsn, rel_vsn) != 2) {
        fclose(f);
        fprintf(stderr, "beam.com: bad " BEAM_COM_RELEASES "/start_erl.data\n");
        beam_com_exit(127, 1);
    }
    fclose(f);

    /* A release made for another ERTS can fail in unexpected ways. */
    if (strcmp(erts_vsn, ERLANG_VERSION) != 0)
        fprintf(stderr, "beam.com: warning: the release is for ERTS %s, "
                "and this is ERTS " ERLANG_VERSION "\n", erts_vsn);

    dir = join(BEAM_COM_RELEASES "/", rel_vsn, "/");
    path = join(dir, "start", ".boot");
    if (!file_exists(path)) {
        fprintf(stderr, "beam.com: %s not found\n", path);
        beam_com_exit(127, 1);
    }
    push(out, "-boot");
    push(out, join(dir, "start", ""));

    path = join(dir, "sys", ".config");
    if (file_exists(path)) {
        push(out, "-config");
        push(out, join(dir, "sys", ""));
    }

    read_vm_args(join(dir, "vm", ".args"), out);
    return 1;
}

/*
 * The reload of new code in a program (src/beam_com_reload, "New code in
 * a running program" of docs/PROGRAMS.md): "-beam_com_reload MS", the
 * time between two checks of the file, and the start of the process.
 * BEAM_COM_RELOAD=MS changes the time, and 0 turns it off; a later
 * -beam_com_reload of the vm.args of the release wins. Only for a program
 * (a release or .args in its zip), not for the tools of beam.com. Not on
 * Windows: there a running file cannot get a new file in its place.
 *
 * The -eval loads the module from its path, also in embedded mode, and
 * an error of it never stops the boot. It runs after the boot script,
 * and beam_com_reload:boot/0 starts the process under kernel_safe_sup.
 */
#define BEAM_COM_RELOAD_EVAL \
    "try code:load_abs(\"" BEAM_COM_ROOT "/lib/beam_com_reload/ebin/beam_com_reload\"), " \
    "beam_com_reload:boot() catch _:_ -> ok end"

static void reload_flag(struct arglist *out, int program)
{
    const char *ms = getenv("BEAM_COM_RELOAD");
    size_t n;

    if (!program || beam_com_is_windows() ||
        !file_exists(BEAM_COM_ROOT "/lib/beam_com_reload/ebin/beam_com_reload.beam"))
        return;
    if (!ms || !*ms)
        ms = "1000";
    /* Only 1 to 9 digits; another value turns the reload off. */
    n = strspn(ms, "0123456789");
    if (ms[n] || n > 9)
        ms = "0";
    push(out, "-beam_com_reload");
    push(out, (char *)ms);
    push(out, "-eval");
    push(out, BEAM_COM_RELOAD_EVAL);
}

static char *home_dir(void)
{
    char *home = getenv("HOME");
    if (!home || !*home)
        home = getenv("USERPROFILE");
    if (!home || !*home)
        home = "/";
    return home;
}

/*
 * --- Windows ----------------------------------------------------------
 *
 * Under Cosmopolitan, ERTS is the Unix build: os:type() is
 * {unix, windows}, so kernel and public_key take their Unix code paths.
 * Two of them do not work on Windows without help:
 *
 * 1. Names. BEAM.com does not use the native resolver (inet_gethost, a
 *    port program) on Windows (C16 of docs/UPSTREAM.md). Kernel uses its
 *    own DNS client (inet_res), which needs name servers. Kernel would
 *    read them from /etc/resolv.conf, which does not exist. Worse,
 *    inet_db watches that file and *replaces* the name server list
 *    with the (empty) content of the missing file before every lookup,
 *    so name servers added with inet_db:add_ns/1 are lost and every
 *    lookup is nxdomain.
 *
 *    BEAM.com writes an inetrc file at start with {resolv_conf, ""} (stop
 *    watching the file), the Windows hosts file, and the name servers of
 *    Windows (from the registry, as Cosmopolitan's own resolver reads
 *    them), and points ERL_INETRC at it.
 *
 * 2. Certificates. public_key:cacerts_get/0 only reads the Windows
 *    certificate store for os:type() {win32, _}, with a Windows-only NIF.
 *    BEAM.com exports the trusted roots of Windows (crypt32) to a PEM
 *    file at start and gives it to public_key with the application
 *    parameter cacerts_path (-public_key cacerts_path "File"), which the
 *    stock public_key honours.
 *
 * Both files are in the temp directory of the user and are removed at
 * exit. The user's own settings win: ERL_INETRC and -public_key
 * cacerts_path are left alone when they are given.
 */

static char *windows_tmp_files[2];

static void windows_remove_tmp_files(void)
{
    size_t i;
    for (i = 0; i < sizeof(windows_tmp_files) / sizeof(*windows_tmp_files); i++)
        if (windows_tmp_files[i])
            unlink(windows_tmp_files[i]);
}

/* Windows paths for Erlang strings: forward slashes, no quotes. */
static void erlang_path(char *s)
{
    for (; *s; s++)
        if (*s == '\\')
            *s = '/';
        else if (*s == '"')
            *s = '_';
}

/* Open a new file in the temp directory: <tmp>/beam_com.<pid>.<suffix> */
static FILE *windows_tmp_file(int slot, const char *suffix, char **pathp)
{
    char name[64];
    char *path;
    FILE *f;

    snprintf(name, sizeof(name), "beam_com.%d.%s", (int)getpid(), suffix);
    path = join(__get_tmpdir(), name, ""); /* __get_tmpdir() ends with '/' */
    erlang_path(path);
    if (!(f = fopen(path, "w"))) {
        free(path);
        return NULL;
    }
    if (!windows_tmp_files[0] && !windows_tmp_files[1])
        atexit(windows_remove_tmp_files);
    windows_tmp_files[slot] = path;
    /* The sandbox of the paths: ERTS reads the file, and the exit
     * removes it. */
    beam_com_fs_allow(path, 1);
    *pathp = path;
    return f;
}

/*
 * Write an inetrc for Windows. The name servers come from the registry
 * (Tcpip\Parameters\Interfaces\*\{Dhcp,}NameServer) through the function
 * that Cosmopolitan's resolver uses. IPv4 only, at most MAXNS (3).
 * Returns the file name, or NULL when the file cannot be made.
 */
static char *windows_write_inetrc(void)
{
    struct resolvconf rc;
    char buf[512], hosts[512];
    const char *hosts_path;
    char *path;
    FILE *f;
    unsigned i;

    if (!(f = windows_tmp_file(0, "inetrc", &path)))
        return NULL;
    fprintf(f, "%%%% Made by BEAM.com at start; see /zip/bin/windows.inetrc.\n"
               "%%%% Set ERL_INETRC to use your own file.\n"
               "{lookup, [file, dns]}.\n"
               "{resolv_conf, \"\"}.\n");
    memset(&rc, 0, sizeof(rc));
    if (__get_resolv_conf(&rc, NULL, 0) == 0) {
        for (i = 0; i < rc.nns && i < MAXNS; i++) {
            const unsigned char *a = rc.ns[i].addr;
            if (rc.ns[i].family == AF_INET)
                fprintf(f, "{nameserver, {%u,%u,%u,%u}}.\n",
                        a[0], a[1], a[2], a[3]);
        }
    }
    /* C:\Windows\System32\drivers\etc\hosts. inet_db only accepts an
     * absolute name (filename:pathtype/1), and for the Unix build of ERTS
     * "C:/..." is relative: write the Cosmopolitan form "/C/...". An
     * entry that kernel does not accept stops the rest of the file, so
     * this line comes last. */
    if ((hosts_path = GetHostsTxtPath(buf, sizeof(buf)))) {
        snprintf(hosts, sizeof(hosts), "%s", hosts_path);
        erlang_path(hosts);
        if (hosts[0] && hosts[1] == ':' && hosts[2] == '/') {
            hosts[1] = hosts[0];
            hosts[0] = '/';
        }
        if (hosts[0] == '/')
            fprintf(f, "{hosts_file, \"%s\"}.\n", hosts);
    }
    if (ferror(f) | fclose(f))
        return NULL;
    return path;
}

/*
 * The trusted root certificates of Windows, as PEM. crypt32.dll is not
 * among the DLLs that Cosmopolitan imports, so it is loaded here. The
 * functions have the calling convention BEAM_COM_NT_ABI.
 * This is what lib/public_key/c_src/public_key.c does on a Windows
 * build of OTP (current user "ROOT" store, X509_ASN_ENCODING).
 */
struct nt_cert_context {
    uint32_t dwCertEncodingType;
    uint8_t *pbCertEncoded;
    uint32_t cbCertEncoded;
    void *pCertInfo;
    void *hCertStore;
};
#define NT_X509_ASN_ENCODING 1u

typedef void *(BEAM_COM_NT_ABI *nt_CertOpenSystemStoreW)(
    uintptr_t hProv, const char16_t *szSubsystemProtocol);
typedef const struct nt_cert_context *(BEAM_COM_NT_ABI
                                       *nt_CertEnumCertificatesInStore)(
    void *hCertStore, const struct nt_cert_context *pPrevCertContext);
typedef int (BEAM_COM_NT_ABI *nt_CertCloseStore)(
    void *hCertStore, uint32_t dwFlags);

static void write_pem_certificate(FILE *f, const uint8_t *der, size_t len)
{
    size_t n, i;
    char *b64 = EncodeBase64((const char *)der, len, &n);
    if (!b64)
        return;
    fputs("-----BEGIN CERTIFICATE-----\n", f);
    for (i = 0; i < n; i += 64)
        fprintf(f, "%.64s\n", b64 + i);
    fputs("-----END CERTIFICATE-----\n", f);
    free(b64);
}

/* Returns the number of certificates written, or -1. */
static int windows_export_cacerts(FILE *f)
{
    int64_t crypt32;
    nt_CertOpenSystemStoreW open_store;
    nt_CertEnumCertificatesInStore enum_certs;
    nt_CertCloseStore close_store;
    const struct nt_cert_context *c = NULL;
    void *store;
    int count = 0;

    if (!(crypt32 = LoadLibrary(u"crypt32.dll")))
        return -1;
    open_store = (nt_CertOpenSystemStoreW)
        GetProcAddress(crypt32, "CertOpenSystemStoreW");
    enum_certs = (nt_CertEnumCertificatesInStore)
        GetProcAddress(crypt32, "CertEnumCertificatesInStore");
    close_store = (nt_CertCloseStore)
        GetProcAddress(crypt32, "CertCloseStore");
    if (!open_store || !enum_certs || !close_store)
        return -1;
    if (!(store = open_store(0, u"ROOT")))
        return -1;
    while ((c = enum_certs(store, c))) {
        if (c->dwCertEncodingType & NT_X509_ASN_ENCODING) {
            write_pem_certificate(f, c->pbCertEncoded, c->cbCertEncoded);
            count++;
        }
    }
    close_store(store, 0);
    return count;
}

/* Returns the PEM file name, or NULL when there are no certificates. */
static char *windows_write_cacerts(void)
{
    char *path;
    FILE *f;
    int count;

    if (!(f = windows_tmp_file(1, "cacerts.pem", &path)))
        return NULL;
    fputs("# Trusted root certificates of Windows, exported by BEAM.com.\n", f);
    count = windows_export_cacerts(f);
    if ((ferror(f) | fclose(f)) || count <= 0) {
        unlink(path);
        windows_tmp_files[1] = NULL;
        return NULL;
    }
    return path;
}

/* The file of windows_write_cacerts(), or NULL: SSL_CERT_FILE of the NIF
 * libraries of Linux (bcn_glibc_getenv() of beam_com_nif_glibc.c). */
const char *beam_com_windows_cacerts(void);

const char *beam_com_windows_cacerts(void)
{
    return windows_tmp_files[1];
}

static int has_arg(const struct arglist *l, const char *arg)
{
    int i;
    for (i = 0; i < l->n; i++)
        if (strcmp(l->v[i], arg) == 0)
            return 1;
    return 0;
}

/*
 * --- SSL_CERT_FILE ----------------------------------------------------
 *
 * OpenSSL, curl, Python and Go read the trusted root certificates from
 * the file of SSL_CERT_FILE. public_key:cacerts_get/0 does not: it reads
 * only the fixed paths of each OS (pubkey_os_cacerts.erl of OTP). A
 * sandbox or a proxy that terminates TLS (such as OpenShell, or the
 * proxy of a company) gives its CA only in that file, so an Erlang
 * client gets "unknown CA" there.
 *
 * When SSL_CERT_FILE names a regular file that BEAM.com can read,
 * BEAM.com gives it to public_key with -public_key cacerts_path, as on
 * Windows. That file replaces the certificates of the OS, as it does for
 * OpenSSL. The user's own -public_key wins.
 *
 * The result: the path, in the form of an Erlang string, or NULL. Outside
 * Windows, it is the real path (absolute), which unveil() gets. The first
 * call finds it, and the next calls give the same result. With
 * --allow-net, the first call is in apply_allow(), before the first
 * unveil(): on OpenBSD, the first unveil() hides the file from stat().
 */
static char *cert_file(void)
{
    static int done;
    static char *path;
    const char *env = getenv("SSL_CERT_FILE");
    struct stat st;

    if (done)
        return path;
    done = 1;
    if (!env || !*env || stat(env, &st) == -1 || !S_ISREG(st.st_mode) ||
        access(env, R_OK) == -1)
        return NULL;
    if (beam_com_is_windows()) {
        if (!(path = strdup(env)))
            die("strdup");
        erlang_path(path);
    } else if (!(path = realpath(env, NULL)) || strpbrk(path, "\\\"")) {
        /* No escape for a backslash or a quote in the Erlang string. */
        free(path);
        path = NULL;
    }
    return path;
}

/* -public_key cacerts_path "SSL_CERT_FILE" to *out, when cert_file()
 * gives a file and *init has no -public_key of the user. 1 if it adds
 * the arguments. */
static int cert_file_setup(const struct arglist *init, struct arglist *out)
{
    char *path;

    if (has_arg(init, "-public_key") || !(path = cert_file()))
        return 0;
    push(out, "-public_key");
    push(out, "cacerts_path");
    push(out, join("\"", path, "\""));
    return 1;
}

/*
 * The FPU of a thread on Windows (C85 of docs/UPSTREAM.md). Windows starts
 * each thread with a precision of 53 bits for the x87 registers. The code
 * of a NIF and the libc need 64 bits for a long double: truncl(-2.5L) was
 * not -2. The libc sets the precision only in the main thread. The wrap of
 * pthread_create() (THREAD_WRAPS of scripts/steps.sh) sets it in each
 * thread: the threads of ERTS, which call the NIFs, and the ones that a
 * NIF starts.
 */
int __real_pthread_create(pthread_t *thread, const pthread_attr_t *attr, void *(*run)(void *),
                          void *arg);
int __wrap_pthread_create(pthread_t *thread, const pthread_attr_t *attr, void *(*run)(void *),
                          void *arg);

#ifdef __x86_64__
struct fpu_thread {
    void *(*run)(void *);
    void *arg;
};

static void *fpu_thread_run(void *p)
{
    struct fpu_thread t = *(struct fpu_thread *)p;
    unsigned short control = 0x37f; /* 64 bits, no traps, to the nearest: as on Linux */

    free(p);
    __asm__ volatile("fldcw\t%0" : : "m"(control));
    return t.run(t.arg);
}
#endif

int __wrap_pthread_create(pthread_t *thread, const pthread_attr_t *attr, void *(*run)(void *),
                          void *arg)
{
#ifdef __x86_64__
    if (beam_com_is_windows()) {
        struct fpu_thread *t = malloc(sizeof(*t));
        int r;
        if (!t)
            return EAGAIN;
        t->run = run;
        t->arg = arg;
        if ((r = __real_pthread_create(thread, attr, fpu_thread_run, t)))
            free(t);
        return r;
    }
#endif
    return __real_pthread_create(thread, attr, run, arg);
}

/*
 * The arguments go to *out, which comes before the arguments of the user
 * (after "-extra", every argument is a plain argument). *init holds the
 * arguments of the user, to see if they give -public_key themselves.
 * The file of SSL_CERT_FILE also wins (see cert_file_setup()).
 */
static void windows_setup(const struct arglist *init, struct arglist *out)
{
    char *path;

    if (!getenv("ERL_INETRC")) {
        path = windows_write_inetrc();
        setenv("ERL_INETRC", path ? path : BEAM_COM_BINDIR "/windows.inetrc", 1);
    }
    if (!has_arg(init, "-public_key") && !has_arg(out, "-public_key") &&
        (path = windows_write_cacerts())) {
        push(out, "-public_key");
        push(out, "cacerts_path");
        push(out, join("\"", path, "\""));
    }
}

/* The environment of the helper program PATH: ENVP (or the current
 * environment) with BEAM_COM_PROGRAM, the name of the helper. */
static char **helper_env(const char *path, char *const envp[])
{
    extern char **environ;
    char *const *src = envp ? envp : environ;
    struct arglist env = {0};
    size_t i;

    for (i = 0; src[i]; i++)
        if (strncmp(src[i], "BEAM_COM_PROGRAM=", 17) != 0)
            push(&env, src[i]);
    push(&env, join("BEAM_COM_PROGRAM=", beam_com_basename(path), ""));
    return env.v;
}

/* A helper of /zip/bin is this file. Another program of the zip runs
 * from a real file (zip_exec()). */
int beam_com_exec_helper(const char *path, char *const argv[],
                         char *const envp[])
{
    if (!beam_com_zip_helper(path))
        return zip_exec(path, argv, envp);
    return beam_com_execve(GetProgramExecutableName(), argv, helper_env(path, envp));
}

/*
 * --- Windows: port programs with posix_spawn() (docs/UPSTREAM.md, C16) ---
 *
 * On Windows, erl_child_setup cannot work: Cosmopolitan cannot pass a file
 * descriptor to another process (SCM_RIGHTS). The spawn driver of
 * sys_drivers.c calls this function in the emulator itself. It starts the
 * program with posix_spawn(). That function gives the child the
 * descriptors that the file actions name, and each descriptor with no
 * O_CLOEXEC. The sockets and the files of the emulator have no O_CLOEXEC,
 * so a file action closes each descriptor from 3 (see spawn_nt_files()):
 * the child gets only 0, 1 and 2 of the emulator and the named ends.
 *
 * cmd: the program (argv != NULL), or the command for "sh -c" (argv ==
 * NULL; sh must be in PATH, for example the sh of Git for Windows). A
 * helper of /zip/bin (beam_com_zip_helper()) is this file, and another
 * program of the zip runs from its copy in the cache (zip_file()). cwd:
 * the directory of the emulator; wd: the directory of the port (relative
 * to cwd), or NULL.
 * in_fd, out_fd: the ends of the pipes for the child, or -1. use_stdio: at
 * fds 0 and 1, else at fds 3 and 4. err_fd: fd 2 of the child. Returns 0
 * and the pid, or an errno value.
 */
/* The path of sh in PATH: sh.exe, else sh. posix_spawnp() of
 * Cosmopolitan (commandv()) does not try the suffixes of Windows. */
static const char *spawn_nt_sh(char *buf, size_t size)
{
    static const char *const names[] = {"sh.exe", "sh"};
    const char *path = getenv("PATH"), *p, *end;
    size_t len, i;

    for (p = path ? path : ""; *p; p = *end ? end + 1 : end) {
        end = strchrnul(p, ':');
        len = end - p;
        for (i = 0; len && i < sizeof(names) / sizeof(names[0]); i++) {
            if (len + 1 + strlen(names[i]) + 1 > size)
                continue;
            memcpy(buf, p, len);
            buf[len] = '/';
            strcpy(buf + len + 1, names[i]);
            if (access(buf, X_OK) == 0)
                return buf;
        }
    }
    return NULL;
}

/* The interpreter of a script (a first line "#!"): 'e' for escript, 's'
 * for another interpreter, or 0 for a program. Windows cannot start a
 * script, for example the rebar3 that Mix runs. */
static int spawn_nt_script(const char *path)
{
    char line[256];
    FILE *f = fopen(path, "r");
    int kind = 0;

    if (!f)
        return 0;
    if (fgets(line, sizeof(line), f) && line[0] == '#' && line[1] == '!')
        kind = strstr(line, "escript") ? 'e' : 's';
    fclose(f);
    return kind;
}

/* The numbers above the last descriptor that a child closes too: another
 * thread can open some before posix_spawn() copies the table. */
#define SPAWN_NT_MORE 64

/*
 * The file actions for the descriptors: IN_FD at the fd FIRST of the
 * child, OUT_FD at FIRST + 1, ERR_FD at 2 (-1: none), and no other
 * descriptor from 3. posix_spawn() runs the actions in order (before
 * 5.1.0, each dup2 action read the table of this process). IN_FD and
 * OUT_FD can be 3 or 4 themselves, so each gets a copy at a free number
 * first. Then each other number from 3 closes, and the copies go to their
 * places.
 *
 * The list has each number, also the ones that are free now: another
 * thread can open a descriptor before posix_spawn() makes the table of the
 * child, and that descriptor must not go to the child. __wrap_close() gives
 * no error for a number that is not open there. In the child, a copy
 * replaces such a new descriptor at its number, and the one of this
 * process stays open.
 *
 * Caution: do not hold __fds_lock() during posix_spawn(). In the child,
 * the libc takes this recursive lock again, but its unlock compares the pid
 * of the child with the pid of the first lock, and refuses. Then the lock
 * is never free again.
 */
static int spawn_nt_files(posix_spawn_file_actions_t *fa, int in_fd, int out_fd, int err_fd,
                          int first)
{
    const int from[2] = {in_fd, out_fd};
    int copy[2] = {-1, -1}, n = (int)g_fds.n, slot = 5, fd, i, err = 0;

    for (i = 0; i < 2 && !err; i++) {
        if (from[i] < 0)
            continue;
        while (slot < n && g_fds.p[slot].kind != kFdEmpty)
            slot++;
        copy[i] = slot++;
        err = posix_spawn_file_actions_adddup2(fa, from[i], copy[i]);
    }
    if (!err && err_fd >= 0)
        err = posix_spawn_file_actions_adddup2(fa, err_fd, 2);
    for (fd = 3; fd < n + SPAWN_NT_MORE && !err; fd++)
        if (fd != copy[0] && fd != copy[1])
            err = posix_spawn_file_actions_addclose(fa, fd);
    for (i = 0; i < 2 && !err; i++)
        if (copy[i] >= 0 && !(err = posix_spawn_file_actions_adddup2(fa, copy[i], first + i)))
            err = posix_spawn_file_actions_addclose(fa, copy[i]);
    return err;
}

/*
 * The wait for a child needs SIGCHLD with its default action. When a
 * program ignores SIGCHLD, a child leaves no exit status (POSIX), and
 * Cosmopolitan does the same on Windows since 5.1.0. ERTS ignores the
 * signal at its start: on Unix, erl_child_setup waits for the programs.
 */
static void spawn_nt_sigchld(void)
{
    struct sigaction sa;

    if (sigaction(SIGCHLD, NULL, &sa) == 0 && sa.sa_handler == SIG_IGN) {
        memset(&sa, 0, sizeof(sa));
        sa.sa_handler = SIG_DFL;
        sigaction(SIGCHLD, &sa, NULL);
    }
}

int beam_com_spawn_nt(const char *cmd, char *const argv[], char *const envp[],
                      const char *cwd, const char *wd, int in_fd, int out_fd,
                      int err_fd, int use_stdio, int *pid)
{
    char sh[PATH_MAX], zpath[PATH_MAX], zfile[PATH_MAX];
    struct arglist script = {0};
    int kind;
    posix_spawn_file_actions_t fa;
    char *sh_argv[] = {"sh", "-c", (char *)cmd, NULL};
    const char *path = cmd;
    char *const *env = envp;
    char **henv = NULL;
    int err;

    /* A program of the zip runs from its copy in the cache. */
    if (argv && beam_com_is_zip(cmd) && !beam_com_zip_helper(cmd)) {
        if ((err = zip_check(cmd, zpath, sizeof(zpath))) ||
            (err = zip_file(zpath, zfile, sizeof(zfile))))
            return err;
        cmd = path = zfile;
    }
    if (argv && beam_com_is_zip(cmd)) {
        path = GetProgramExecutableName();
        env = henv = helper_env(cmd, envp);
    } else if (!argv && !(path = spawn_nt_sh(sh, sizeof(sh)))) {
        return ENOENT;
    } else if (argv && (kind = spawn_nt_script(cmd))) {
        /* An escript runs with this file ("beam.com escript FILE ARGS"),
         * another script with the sh in PATH ("sh FILE ARGS"). */
        if (kind == 'e') {
            path = GetProgramExecutableName();
            push(&script, (char *)path);
            push(&script, "escript");
        } else if ((path = spawn_nt_sh(sh, sizeof(sh)))) {
            push(&script, "sh");
        } else {
            return ENOENT;
        }
        push(&script, (char *)cmd);
        for (size_t i = 1; argv[0] && argv[i]; i++)
            push(&script, argv[i]);
        argv = script.v;
    }
    if ((err = posix_spawn_file_actions_init(&fa)))
        return err;
    /* The same order as erl_child_setup: chdir(cwd), then chdir(wd). A
     * cwd that does not open is not an error there either. */
    if (cwd && access(cwd, F_OK) == 0)
        err = posix_spawn_file_actions_addchdir_np(&fa, cwd);
    if (!err && wd)
        err = posix_spawn_file_actions_addchdir_np(&fa, wd);
    spawn_nt_sigchld();
    if (!err)
        err = spawn_nt_files(&fa, in_fd, out_fd, err_fd, use_stdio ? 0 : 3);
    if (!err)
        err = posix_spawn(pid, path, &fa, NULL, argv ? argv : sh_argv, env);
    posix_spawn_file_actions_destroy(&fa);
    free(script.v);
    if (henv) {
        /* helper_env() makes the list and its last entry (the name). */
        size_t n = 0;
        while (henv[n])
            n++;
        free(henv[n - 1]);
        free(henv);
    }
    return err;
}

/*
 * --- macOS arm64: posix_spawn() of libSystem (docs/UPSTREAM.md, C32) ---
 *
 * On XNU arm64, the APE loader gives Cosmopolitan its system calls, and
 * its fork() is the fork() of libSystem, which runs the fork handlers of
 * libSystem in the child. When the emulator has threads, the child can
 * hang in the handlers of libobjc or libxpc before its execve(). The
 * posix_spawn() of libSystem runs no fork handlers. The loader gives
 * dlopen() and dlsym(), so this file calls it through cosmo_dlopen().
 *
 * Caution: the trampoline of cosmo_dltramp() blocks all signals during
 * the call, and posix_spawn() gives the new program the signal mask of
 * the caller. Thus the attributes set an empty mask (C70): else
 * erl_child_setup, and each port program after it, starts with HUP, INT,
 * QUIT, USR1, USR2, TERM and the other signals blocked.
 */
typedef void *xnu_spawn_actions_t; /* posix_spawn_file_actions_t of XNU */
typedef void *xnu_spawn_attr_t;    /* posix_spawnattr_t of XNU */
typedef uint32_t xnu_sigset_t;     /* sigset_t of XNU: 32 bits */
#define XNU_POSIX_SPAWN_SETSIGMASK 0x0008
#define XNU_POSIX_SPAWN_SETSID 0x0400

struct xnu_spawn {
    int (*spawn)(int *, const char *, const xnu_spawn_actions_t *,
                 const xnu_spawn_attr_t *, char *const[], char *const[]);
    int (*actions_init)(xnu_spawn_actions_t *);
    int (*actions_destroy)(xnu_spawn_actions_t *);
    int (*actions_adddup2)(xnu_spawn_actions_t *, int, int);
    int (*actions_addclose)(xnu_spawn_actions_t *, int);
    int (*attr_init)(xnu_spawn_attr_t *);
    int (*attr_destroy)(xnu_spawn_attr_t *);
    int (*attr_setflags)(xnu_spawn_attr_t *, short);
    int (*attr_setsigmask)(xnu_spawn_attr_t *, const xnu_sigset_t *);
    int (*executable_path)(char *, unsigned *);
};

/* The functions of libSystem, or 0 when one is not there. */
static int xnu_spawn_load(struct xnu_spawn *x)
{
    static const char *const names[] = {
        "posix_spawn", "posix_spawn_file_actions_init",
        "posix_spawn_file_actions_destroy", "posix_spawn_file_actions_adddup2",
        "posix_spawn_file_actions_addclose", "posix_spawnattr_init",
        "posix_spawnattr_destroy", "posix_spawnattr_setflags",
        "posix_spawnattr_setsigmask", "_NSGetExecutablePath"};
    void *fns[sizeof(names) / sizeof(names[0])];
    void *lib;
    size_t i;

    if (!(lib = cosmo_dlopen("/usr/lib/libSystem.B.dylib", RTLD_LAZY)))
        return 0;
    for (i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
        void *f = cosmo_dlsym(lib, names[i]);
        if (!f || !(fns[i] = cosmo_dltramp(f)))
            return 0;
    }
    memcpy(x, fns, sizeof(fns));
    return 1;
}

/*
 * Starts the helper program PATH (a /zip/bin path) with ARGV, as
 * beam_com_exec_helper() does, but with posix_spawn() of libSystem on
 * macOS arm64: FD3 at fd 3, OTHER and FD3 closed (as the child of
 * forker_start() does), in a new session, with no signal blocked. The
 * loader runs the file again
 * ("LOADER - FILE ARGV0 ARGV1 ..."). Returns the pid, or -1 on the other
 * systems and on an error (then the caller uses fork()).
 */
int beam_com_spawn_helper(const char *path, char *const argv[], int fd3,
                          int other)
{
    struct xnu_spawn x;
    xnu_spawn_actions_t actions;
    xnu_spawn_attr_t attr;
    xnu_sigset_t no_signals = 0;
    struct arglist args = {0};
    char loader[4096];
    unsigned size = sizeof(loader);
    int pid = -1, rc, i;

    if (!IsXnuSilicon() || !beam_com_zip_helper(path) || !xnu_spawn_load(&x))
        return -1;
    /* The file of this process is the loader (.ape-1.10). */
    if (x.executable_path(loader, &size) != 0)
        return -1;
    push(&args, loader);
    push(&args, "-");
    push(&args, GetProgramExecutableName());
    for (i = 0; argv[i]; i++)
        push(&args, argv[i]);

    if (x.actions_init(&actions) != 0)
        return -1;
    if (x.attr_init(&attr) != 0) {
        x.actions_destroy(&actions);
        return -1;
    }
    rc = 0;
    if (fd3 != 3)
        rc |= x.actions_adddup2(&actions, fd3, 3);
    if (other != 3)
        rc |= x.actions_addclose(&actions, other);
    if (fd3 != 3)
        rc |= x.actions_addclose(&actions, fd3);
    rc |= x.attr_setsigmask(&attr, &no_signals);
    rc |= x.attr_setflags(&attr, XNU_POSIX_SPAWN_SETSID | XNU_POSIX_SPAWN_SETSIGMASK);
    if (rc == 0)
        rc = x.spawn(&pid, loader, &actions, &attr, args.v, helper_env(path, NULL));
    x.attr_destroy(&attr);
    x.actions_destroy(&actions);
    verbose("beam.com: posix_spawn of %s with the APE loader %s: %s\n", path, loader,
            rc == 0 ? "ok" : strerror(__errno_xnu2linux(rc)));
    if (rc != 0)
        return -1;
    return pid;
}

/*
 * fork() for erl_child_setup (docs/UPSTREAM.md, C36). On macOS arm64, the
 * fork() of Cosmopolitan blocks all signals, calls the fork() of
 * libSystem, and then makes its list of threads again in the child. In CI,
 * a child once faulted in that list (in __dll_remove()), and because the
 * signals were blocked, the fault did not stop it: the child ran the same
 * store again forever, and the emulator waited for it. erl_child_setup
 * has one thread, so the locks of the fork() of Cosmopolitan have no other
 * holder. Here the child gets the fork() of libSystem through the
 * trampoline of cosmo_dlopen(), which blocks the signals only during the
 * call, and the child keeps the list of its parent. A fault in the child
 * then stops it with a report. On the other systems, and when a function
 * of libSystem is not there, this is fork().
 */
static int helper_fork(void)
{
    static int (*xnu_fork)(void);
    static int *(*xnu_errno)(void);
    static int loaded;
    void *lib, *f, *e;
    int pid;

    if (!IsXnuSilicon())
        return fork();
    if (!loaded) {
        loaded = 1;
        if ((lib = cosmo_dlopen("/usr/lib/libSystem.B.dylib", RTLD_LAZY)) &&
            (f = cosmo_dlsym(lib, "fork")) && (e = cosmo_dlsym(lib, "__error"))) {
            xnu_errno = cosmo_dltramp(e);
            xnu_fork = xnu_errno ? cosmo_dltramp(f) : 0;
        }
    }
    if (!xnu_fork)
        return fork();
    pid = xnu_fork();
    /* The errno of libSystem has a number of XNU. Cosmopolitan has the
     * numbers of Linux on each system. */
    if (pid == -1)
        errno = __errno_xnu2linux(*xnu_errno());
    return pid;
}

/* The fork of each port program. The child has one thread: its execve
 * gives SIGSYS the default action (__wrap___sys_execve(), C70). */
int beam_com_helper_fork(void)
{
    int pid = helper_fork();

    if (pid == 0)
        port_child = 1;
    return pid;
}

/*
 * Distributed Erlang needs epmd. It starts only for -sname, -name (the
 * long form) or -remsh, never otherwise, as erlexec starts "epmd -daemon"
 * before the emulator (unless -start_epmd false). epmd is this file: the
 * child runs as epmd (BEAM_COM_PROGRAM), and "-daemon" returns at once
 * when an epmd already runs, or after the daemon has started.
 */
static void start_epmd(struct arglist *all)
{
    extern char **environ;
    struct arglist env = {0};
    char *args[] = {"epmd", "-daemon", NULL};
    int i, named = 0, status;
    pid_t pid;

    for (i = 0; i < all->n; i++) {
        if (strcmp(all->v[i], "-sname") == 0 || strcmp(all->v[i], "-name") == 0 ||
            strcmp(all->v[i], "-remsh") == 0)
            named = 1;
        if (strcmp(all->v[i], "-start_epmd") == 0 && i + 1 < all->n &&
            strcmp(all->v[i + 1], "false") == 0)
            return;
    }
    if (!named)
        return;
    for (i = 0; environ[i]; i++)
        if (strncmp(environ[i], "BEAM_COM_PROGRAM=", 17) != 0)
            push(&env, environ[i]);
    push(&env, "BEAM_COM_PROGRAM=epmd");
    if ((pid = fork()) == 0) {
        beam_com_execve(GetProgramExecutableName(), args, env.v);
        _exit(127);
    }
    if (pid > 0)
        waitpid(pid, &status, 0);
}

#ifdef __x86_64__
/*
 * Windows on ARM64. Windows runs this x86_64 half of the file under its
 * x64 emulation. The aarch64 half runs as native code: its libc has the
 * Windows layer of the cosmocc of sntran/cosmopolitan. With WIN_ARM64=1
 * in scripts/steps.sh, the zip has the loader of that half,
 * bin/ape-arm64.exe of cosmocc (ape/ape-arm64.c of sntran/cosmopolitan).
 *
 * This function writes the loader to a file of the cache, and this
 * process becomes the loader (execv), with this file and the arguments.
 * The name of the file has a hash of the loader. Each start compares the
 * file with the loader of the zip, and writes a file that is different
 * again: a changed file does not run.
 *
 * It returns when the system is not Windows on ARM64, when the zip has
 * no loader, with BEAM_COM_NATIVE=0, and on an error. Then the x86_64
 * half continues.
 */
#define BEAM_COM_ARM64_LOADER BEAM_COM_BINDIR "/ape-arm64.exe"
#define BEAM_COM_MACHINE_ARM64 0xAA64 /* IMAGE_FILE_MACHINE_ARM64 */

typedef int(BEAM_COM_NT_ABI *nt_IsWow64Process2)(int64_t process, uint16_t *process_machine,
                                                 uint16_t *native_machine);

/* The content of a file, or NULL. */
static char *read_whole_file(const char *path, size_t *size)
{
    struct stat st;
    char *data = NULL;
    int fd = open(path, O_RDONLY);

    if (fd < 0)
        return NULL;
    if (fstat(fd, &st) == 0 && st.st_size > 0 && st.st_size < (1 << 20) &&
        (data = malloc(st.st_size)) && read(fd, data, st.st_size) != st.st_size) {
        free(data);
        data = NULL;
    }
    close(fd);
    if (data)
        *size = st.st_size;
    return data;
}

static void win_arm64_start(int argc, char **argv)
{
    const char *native = getenv("BEAM_COM_NATIVE");
    nt_IsWow64Process2 is_wow64;
    uint16_t process_machine = 0, native_machine = 0;
    uint64_t hash = 14695981039346656037ull; /* FNV-1a */
    char *loader, *old, *dir, *path, *tmp, *self, **args, name[64];
    size_t size, old_size = 0, i;
    int fd, named;

    if (!beam_com_is_windows() || (native && strcmp(native, "0") == 0))
        return;
    /* -1: the pseudo handle of this process (GetCurrentProcess()). */
    is_wow64 = (nt_IsWow64Process2)GetProcAddress(GetModuleHandle("kernel32.dll"),
                                                  "IsWow64Process2");
    if (!is_wow64 || !is_wow64(-1, &process_machine, &native_machine) ||
        native_machine != BEAM_COM_MACHINE_ARM64)
        return;
    if (!(loader = read_whole_file(BEAM_COM_ARM64_LOADER, &size)) || !(dir = cache_dir()))
        return;
    for (i = 0; i < size; i++)
        hash = (hash ^ (unsigned char)loader[i]) * 1099511628211ull;
    snprintf(name, sizeof(name), "/ape-arm64-%016llx.exe", (unsigned long long)hash);
    path = join(dir, name, "");
    old = read_whole_file(path, &old_size);
    if (!old || old_size != size || memcmp(old, loader, size) != 0) {
        snprintf(name, sizeof(name), ".%d.tmp", (int)getpid());
        tmp = join(path, name, "");
        make_dirs(dir);
        fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC, 0755);
        if (fd < 0 || write(fd, loader, size) != (ssize_t)size || close(fd) != 0 ||
            rename(tmp, path) != 0) {
            unlink(tmp);
            return;
        }
    }
    /* The path of this file for Windows: /C/dir/file is C:/dir/file. */
    self = strdup(GetProgramExecutableName());
    if (self[0] == '/' && self[1] && self[2] == '/') {
        self[0] = self[1];
        self[1] = ':';
    }
    /* The native half gets the path of this file as argv[0]. The name of
     * the program in argv[0] (the name of a link) goes in the
     * environment, as from beam_com_exec_helper(). */
    if (!(args = calloc(argc + 2, sizeof(char *))))
        return;
    named = !getenv("BEAM_COM_PROGRAM");
    if (named)
        setenv("BEAM_COM_PROGRAM", beam_com_basename(argv[0]), 1);
    args[0] = path;
    args[1] = self;
    for (i = 1; i < (size_t)argc; i++)
        args[i + 1] = argv[i];
    fflush(stdout);
    fflush(stderr);
    execv(path, args);
    if (named)
        unsetenv("BEAM_COM_PROGRAM");
}
#endif

void beam_com_main(int *argcp, char ***argvp)
{
    int argc = *argcp;
    char **argv = *argvp;
    const char *name;
    char *program;
    struct arglist file = {0}, emu = {0}, init = {0}, certs = {0}, all = {0};
    int i, extra = 0, used_cli = 0, has_release, has_args, erl_mode, make_mode;
    int is_program = 0;
    const char *tool;

#ifdef __x86_64__
    win_arm64_start(argc, argv);
#endif
    name = beam_com_basename(argv[0]);
    program = getenv("BEAM_COM_PROGRAM");

    /* Set by beam_com_exec_helper(). Remove it, so that the programs
     * that the helper starts do not see it. */
    if (program) {
        name = strdup(program);
        unsetenv("BEAM_COM_PROGRAM");
    }

    /* A backtrace (with the symbols of /zip/.symtab.*) when the emulator
     * dies on a fatal signal: SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGTRAP or
     * SIGABRT. ERTS does not use these signals, and it sets its own
     * handler for SIGQUIT later. BEAM_COM_CRASH_REPORTS=0 turns it off. */
    if (!getenv("BEAM_COM_CRASH_REPORTS") ||
        strcmp(getenv("BEAM_COM_CRASH_REPORTS"), "0") != 0)
        ShowCrashReports();

    apply_sandbox(starts_with(name, "erl_child_setup") ||
                  starts_with(name, "inet_gethost") || starts_with(name, "epmd"));

    /* Native NIF objects (c_src/cosmo/beam_com_nif.c): load_nif/2 tries
     * PATH.ARCH.o before the NIF libraries in WebAssembly. After the
     * constructors, which set the loader of WebAssembly. */
    beam_com_nif_hook();

    if (starts_with(name, "erl_child_setup")) {
        exec_prepare();
        zip_rules();
        zip_cache_absolute();
        exit(erl_child_setup_main(argc, argv));
    }
    if (starts_with(name, "inet_gethost"))
        exit(inet_gethost_main(argc, argv));
    /* epmd: started by start_epmd() below, or by the user ("epmd
     * -names", with a link named epmd, or "beam.com epmd -names"). */
    if (starts_with(name, "epmd"))
        exit(epmd_main(argc, argv));
    if (argc > 1 && strcmp(argv[1], "epmd") == 0 && file_exists(BEAM_COM_TOOL) &&
        !file_exists(BEAM_COM_RELEASES "/start_erl.data")) {
        argv[1] = "epmd";
        exit(epmd_main(argc - 1, argv + 1));
    }
    /* inotifywait: the file watcher (c_src/cosmo/beam_com_watch.c), by name
     * (the link that watch_link() makes) or as "beam.com inotifywait". */
    if (starts_with(name, "inotifywait"))
        exit(beam_com_inotifywait_main(argc, argv));
    if (argc > 1 && strcmp(argv[1], "inotifywait") == 0 && file_exists(BEAM_COM_TOOL) &&
        !file_exists(BEAM_COM_RELEASES "/start_erl.data"))
        exit(beam_com_inotifywait_main(argc - 1, argv + 1));
    /* mac_listener: the same watcher, as the watcher of file_system on
     * macOS (the script that watch_link() makes), or "beam.com
     * mac_listener". */
    if (starts_with(name, "mac_listener"))
        exit(beam_com_mac_listener_main(argc, argv));
    if (argc > 1 && strcmp(argv[1], "mac_listener") == 0 && file_exists(BEAM_COM_TOOL) &&
        !file_exists(BEAM_COM_RELEASES "/start_erl.data"))
        exit(beam_com_mac_listener_main(argc - 1, argv + 1));

    /* ssh_agent_bridge: the connection of the git client to an SSH agent,
     * a named pipe on Windows (c_src/cosmo/beam_com_agent.c). The git
     * client starts it as /zip/bin/ssh_agent_bridge. */
    if (starts_with(name, "ssh_agent_bridge"))
        exit(beam_com_ssh_agent_main(argc, argv));
    /* git_sha1dc: the SHA-1 check of the git client, with the collision
     * detection of git (c_src/cosmo/beam_com_sha1dc.c). The git client
     * starts it as /zip/bin/git_sha1dc. No other helper name starts with
     * "git_sha1dc", and "git_sha1dc" starts with no other helper name. */
    if (starts_with(name, "git_sha1dc"))
        exit(beam_com_sha1dc_main(argc, argv));

    /* The tools of a build with a Makefile (c_src/cosmo/beam_com_cc.c), and
     * the directory with their names, for beam_com_cc_make.erl. */
    if ((i = beam_com_cc_main(name, argc, argv)) != -1)
        exit(i);
    if (strcmp(name, "cc_links") == 0)
        exit(cc_links());

    /* make: the program that make_link() makes, for elixir_make. It runs
     * beam_com_make (the commands of beam.com, below). */
    make_mode = is_make(name) && file_exists(BEAM_COM_TOOL) &&
                !file_exists(BEAM_COM_RELEASES "/start_erl.data");

    /* erl mode: the program behaves as erl (the runtime of its zip, with
     * /zip as the root and all its applications in the code path), not
     * as its release. For code that starts another Erlang node of the
     * program (peer, or a worker in a sandbox): run the program file with
     * the name "erl" (a link), or with BEAM_COM_ERL=1. All the arguments
     * are erl arguments. */
    erl_mode = strcmp(name, "erl") == 0 || strcmp(name, "erl.exe") == 0 ||
               strcmp(name, "erl.com") == 0 ||
               (getenv("BEAM_COM_ERL") && strcmp(getenv("BEAM_COM_ERL"), "1") == 0);
    /* beam.com with the flags of erl ("beam.com -sname me -remsh app",
     * "beam.com +S 1 -eval ..."): erl mode too, in a file without a
     * release (whose arguments are its own). The flags of beam.com itself
     * (run and -o, see beam_com_flag()) are not. Not for a tool
     * (elixir.com -e ...). */
    if (!erl_mode && !make_mode && argc > 1 && (argv[1][0] == '-' || argv[1][0] == '+') &&
        !elixir_tool(name) && !beam_com_flag(argv[1]) && file_exists(BEAM_COM_TOOL) &&
        !file_exists(BEAM_COM_RELEASES "/start_erl.data"))
        erl_mode = 1;
    /* "app.com remote": a shell in the running node of the release in
     * the zip, as "bin/app remote" of rebar3 and mix release: erl mode
     * with -remsh and the node name (-sname or -name) and -setcookie of
     * the vm.args of the release. The new node is hidden, and gets a
     * random name (-remsh does that since OTP 25). */
    if (!erl_mode && argc > 1 && strcmp(argv[1], "remote") == 0 &&
        file_exists(BEAM_COM_RELEASES "/start_erl.data")) {
        struct arglist rel = {0}, args = {0};
        const char *node = NULL, *cookie = NULL;

        read_release(&rel);
        for (i = 0; i + 1 < rel.n; i++) {
            if (strcmp(rel.v[i], "-sname") == 0 || strcmp(rel.v[i], "-name") == 0)
                node = rel.v[i + 1];
            else if (strcmp(rel.v[i], "-setcookie") == 0)
                cookie = rel.v[i + 1];
        }
        if (!node) {
            fprintf(stderr, "%s: remote: the release has no -sname or -name "
                            "(in its vm.args)\n", name);
            exit(1);
        }
        push(&args, argv[0]);
        push(&args, "-remsh");
        push(&args, (char *)node);
        push(&args, "-hidden");
        if (cookie) {
            push(&args, "-setcookie");
            push(&args, (char *)cookie);
        }
        for (i = 2; i < argc; i++)
            push(&args, argv[i]);
        argc = args.n;
        argv = args.v;
        erl_mode = 1;
    }
    /* The tools: escript, rebar3, and the Elixir tools as the scripts of Elixir
     * start them. The name of the file (a copy or a link named mix.com,
     * iex.com, elixir.com, elixirc.com or escript, with or without .com
     * or .exe), or the first argument of the file ("beam.com mix test").
     * They run with all the applications of the zip in the code path. */
    tool = erl_mode || make_mode ? NULL : elixir_tool(name);
    if (!erl_mode && !make_mode && !tool && argc > 1 && file_exists(BEAM_COM_TOOL) &&
        (tool = elixir_tool(argv[1])) && strchr(argv[1], '.') == NULL) {
        /* "beam.com mix test": mix gets "test". */
        argv[1] = argv[0];
        argv++;
        argc--;
    }
    /* "iex -S mix": Elixir looks for an executable mix in PATH and
     * loads it as a script; the script of mix is in the zip. */
    if (tool && (strcmp(tool, "iex") == 0 || strcmp(tool, "elixir") == 0)) {
        for (i = 1; i + 1 < argc; i++) {
            if (strcmp(argv[i], "-S") == 0) {
                if (strcmp(argv[i + 1], "mix") == 0)
                    argv[i + 1] = BEAM_COM_BINDIR "/mix";
                break;
            }
        }
    }
    if (tool && strcmp(tool, "rebar3") == 0 && !file_exists(BEAM_COM_BINDIR "/rebar3")) {
        fprintf(stderr, "beam.com: rebar3 is not in this file "
                        "(a custom build with REBAR3=1 has it)\n");
        exit(1);
    }
    if (tool && strcmp(tool, "escript") != 0 && strcmp(tool, "rebar3") != 0 &&
        !zip_has_elixir()) {
        fprintf(stderr, "beam.com: %s: Elixir is not in this file "
                        "(built with ELIXIR=0)\n", tool);
        exit(1);
    }
    if (erl_mode) {
        int own_boot = 0;
        unsetenv("BEAM_COM_ERL");
        /* As erl: "-boot FILE" of the user in place of start_clean (init
         * takes the first -boot). */
        for (i = 1; i < argc; i++)
            if (strcmp(argv[i], "-boot") == 0)
                own_boot = 1;
        if (!own_boot) {
            push(&file, "-boot");
            push(&file, BEAM_COM_BINDIR "/start_clean");
        }
        /* $(shell erl ...) of a Makefile (beam_com_cc_make.erl): the output
         * is a value of the Makefile, and a report of the logger must not
         * be a part of it. */
        if (getenv("BEAM_COM_CC_ARCH")) {
            push(&file, "-kernel");
            push(&file, "logger_level");
            push(&file, "none");
        }
        push(&file, "...");
        has_release = 1;
        has_args = 0;
    } else if (tool && (strcmp(tool, "escript") == 0 || strcmp(tool, "rebar3") == 0)) {
        /* As the escript program of OTP: "escript FILE ARGS". rebar3 is
         * the escript bin/rebar3 of the zip: "escript /zip/bin/rebar3 ARGS". */
        int rebar3 = strcmp(tool, "rebar3") == 0;
        push(&file, "-boot");
        push(&file, BEAM_COM_BINDIR "/no_dot_erlang");
        push(&file, "-noshell");
        if (rebar3)
            escript_flags(BEAM_COM_BINDIR "/rebar3", &file);
        else if (argc > 1)
            escript_flags(argv[1], &file);
        push(&file, "-run");
        push(&file, "escript");
        push(&file, "start");
        push(&file, "-extra");
        if (rebar3)
            push(&file, BEAM_COM_BINDIR "/rebar3");
        has_release = 1;
        has_args = 0;
    } else if (tool) {
        watch_link();
        make_link();
        rebar3_link();
        escript_link();
        push(&file, "-boot");
        push(&file, BEAM_COM_BINDIR "/start_clean");
        push(&file, "-noshell");
        elixir_paths(&file);
        /* elixir_make runs make for a package with a NIF library in
         * WebAssembly in beam.com (beam_com_make.erl), not a download of
         * a native library that beam.com cannot load. */
        push(&file, "-s");
        push(&file, "beam_com_make");
        push(&file, "force_build");
        if (strcmp(tool, "iex") == 0) {
            push(&file, "-user");
            push(&file, "elixir");
            push(&file, "-extra");
            push(&file, "--no-halt");
            push(&file, "+iex");
        } else {
            push(&file, "-s");
            push(&file, "elixir");
            push(&file, "start_cli");
            push(&file, "-extra");
            if (strcmp(tool, "elixirc") == 0)
                push(&file, "+elixirc");
            else if (strcmp(tool, "mix") == 0)
                push(&file, BEAM_COM_BINDIR "/mix");
        }
        has_release = 1;
        has_args = 0;
    } else {
        has_release = read_release(&file);
        has_args = read_zip_args(&file);
        is_program = has_release || has_args;
    }
    if (!erl_mode && !tool && file_exists(BEAM_COM_TOOL) && !has_release && !has_args) {
        /* The command line of beam.com (run, -o, --help, --version), when
         * the zip has no release (the default beam.com). It gets the
         * arguments with init:get_plain_arguments() (after "-extra",
         * below). A run ends with BEAM_COM_RUN, the executable to run
         * (run_exec(), at exit). */
        if (!make_mode) {
            for (i = 1; i < argc; i++)
                if (strcmp(argv[i], "--") == 0)
                    break;
            run_argc = i < argc ? argc - i - 1 : 0;
            run_argv = argv + argc - run_argc;
            if (getenv("BEAM_COM_RUN_CHILD")) {
                unsetenv("BEAM_COM_RUN_CHILD");
            } else {
                run_setup();
                if (beam_com_is_windows())
                    run_in_child(argv);
                atexit(run_exec);
            }
        }
        file = (struct arglist){0};
        push(&file, "-boot");
        push(&file, BEAM_COM_BINDIR "/start_clean");
        push(&file, "-noshell");
        push(&file, "-run");
        push(&file, make_mode ? "beam_com_make" : "beam_com");
        push(&file, "main");
        has_release = 1;
        has_args = 0;
    }
    if (!has_release && !has_args) {
        beam_com_fs_start();
        return; /* Not a bundle: behave like a plain beam.smp. */
    }

    /* ERL_FLAGS has more flags, as with erl, and ELIXIR_ERL_OPTIONS for
     * the Elixir tools, as with the scripts of Elixir. */
    {
        const char *flag_vars[2];
        int v;
        flag_vars[0] = "ERL_FLAGS";
        flag_vars[1] = tool ? "ELIXIR_ERL_OPTIONS" : NULL;
        for (v = 0; v < 2; v++) {
            struct arglist flags = {0};
            char *copy, *word, *save;
            if (!flag_vars[v] || !getenv(flag_vars[v]))
                continue;
            copy = strdup(getenv(flag_vars[v]));
            for (word = strtok_r(copy, " \t\r\n", &save); word;
                 word = strtok_r(NULL, " \t\r\n", &save))
                push(&flags, word);
            for (i = 0; i < flags.n; i++)
                add_user_arg(&emu, &init, flags.v, &i, flags.n, &extra);
        }
    }

    for (i = 0; i < file.n; i++) {
        if (strcmp(file.v[i], "...") == 0) {
            int j;
            for (j = 1; j < argc; j++)
                add_user_arg(&emu, &init, argv, &j, argc, &extra);
            used_cli = 1;
        } else {
            add_user_arg(&emu, &init, file.v, &i, file.n, &extra);
        }
    }

    /* Without "...", the command line arguments are plain arguments
     * for the program (init:get_plain_arguments/0). */
    if (!used_cli && argc > 1) {
        if (!extra)
            push(&init, "-extra");
        for (i = 1; i < argc; i++)
            push(&init, argv[i]);
    }

    /* The file of SSL_CERT_FILE for public_key (see cert_file()). */
    cert_file_setup(&init, &certs);
    /* On Windows, kernel does not use the native resolver (inet_gethost).
     * Give kernel the name servers of Windows and public_key the
     * certificates of Windows (see windows_setup()). */
    if (beam_com_is_windows())
        windows_setup(&init, &certs);

    setenv("ROOTDIR", BEAM_COM_ROOT, 1);
    setenv("BINDIR", BEAM_COM_BINDIR, 1);
    setenv("EMU", "beam", 1);
    setenv("PROGNAME", "beam.com", 1);

    push(&all, argv[0]);
    for (i = 0; i < emu.n; i++)
        push(&all, emu.v[i]);
    push(&all, "--");
    push(&all, "-root");
    push(&all, BEAM_COM_ROOT);
    push(&all, "-bindir");
    push(&all, BEAM_COM_BINDIR);
    push(&all, "-progname");
    push(&all, "beam.com");
    push(&all, "--");
    push(&all, "-home");
    push(&all, home_dir());
    /* The path of this file, for the program: init:get_argument(
     * beam_com_exe) (for example to start it again in erl mode). */
    push(&all, "-beam_com_exe");
    push(&all, GetProgramExecutableName());
    reload_flag(&all, is_program);
    push(&all, "--");
    for (i = 0; i < certs.n; i++)
        push(&all, certs.v[i]);
    for (i = 0; i < init.n; i++)
        push(&all, init.v[i]);

    start_epmd(&all);

    if (getenv("BEAM_COM_VERBOSE"))
        verbose_args(&all);

    *argcp = all.n;
    *argvp = all.v;
    /* The check of the paths starts now, after the files of the start
     * (windows_setup()). */
    beam_com_fs_start();
}

/*
 * The default stack of a new thread (C46 of docs/UPSTREAM.md).
 * Cosmopolitan gives 80 KB (GetStackSize()) to a thread that does not set
 * its stack size, where glibc gives 8 MB and the C runtime of Windows
 * gives 1 MB. A thread of a NIF library, for example a worker of libvips
 * (glib) that encodes AVIF with aom, then writes past its stack.
 * pthread_create() of Cosmopolitan calls this function for a thread with
 * no attributes. This pthread_attr_init() takes the place of the one of
 * Cosmopolitan, with a default of 1 MB. The threads of ERTS set their own
 * stack sizes.
 */
#define BEAM_COM_THREAD_STACK (1024 * 1024)

errno_t pthread_attr_init(pthread_attr_t *attr) {
    *attr = (pthread_attr_t){
        .__stacksize = BEAM_COM_THREAD_STACK,
        .__guardsize = getpagesize(),
    };
    return 0;
}
