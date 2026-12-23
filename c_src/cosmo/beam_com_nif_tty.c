/*
 * BEAM.com: the settings of a terminal for a NIF library of Linux.
 * beam_com_nif_glibc.c includes this file.
 *
 * Linux has two structures for the settings: struct termios of glibc and
 * musl (60 bytes), and the one of the kernel (36 bytes for TCGETS, and 44
 * bytes with the speeds for TCGETS2). Cosmopolitan has a third one on each
 * system. On the BSD systems and macOS, the flags, the places in c_cc and
 * the speeds also have other numbers. The functions here change the
 * settings of the system to the settings of the kernel of Linux, and back.
 *
 * tcsetattr() first reads the settings of the terminal. A flag of the
 * system that Linux does not have keeps its value.
 */
#include <sys/ioctl.h>
#include <termios.h>

/* struct termios2 of the kernel of Linux. TCGETS has the first 36 bytes. */
struct bcn_ktermios {
    uint32_t iflag, oflag, cflag, lflag;
    uint8_t line, cc[19];
    uint32_t ispeed, ospeed;
};
#define BCN_KTERMIOS 36

/* struct termios of glibc and musl. */
struct bcn_gtermios {
    uint32_t iflag, oflag, cflag, lflag;
    uint8_t line, cc[32];
    uint32_t ispeed, ospeed;
};

#define BCN_CBAUD 0x100fu
#define BCN_CBAUDEX 0x1000u

/* The speeds of the codes 0 to 15, and 0x1001 to 0x100f. */
static const uint32_t bcn_tty_speeds[2][16] = {
    { 0, 50, 75, 110, 134, 150, 200, 300, 600, 1200, 1800, 2400, 4800, 9600, 19200, 38400 },
    { 0, 57600, 115200, 230400, 460800, 500000, 576000, 921600, 1000000, 1152000, 1500000,
      2000000, 2500000, 3000000, 3500000, 4000000 },
};

static uint32_t bcn_tty_code(uint32_t speed)
{
    uint32_t i;
    for (i = 1; i < 32; i++)
        if (speed && bcn_tty_speeds[i / 16][i % 16] == speed)
            return i / 16 * BCN_CBAUDEX | i % 16;
    return speed ? 15 : 0;
}

static uint32_t bcn_tty_speed(uint32_t code)
{
    return bcn_tty_speeds[(code & BCN_CBAUDEX) != 0][code & 15];
}

/* The flags F of Linux in the settings T (SET), or the flags of T. Which:
 * 0 iflag, 1 oflag, 2 cflag, 3 lflag. */
static uint32_t bcn_tty_flags(int which, uint32_t f, uint32_t t, int set)
{
    const struct {
        int which;
        uint32_t l, h;
    } v[] = {
        { 0, 0x1, IGNBRK },     { 0, 0x2, BRKINT },     { 0, 0x4, IGNPAR },
        { 0, 0x8, PARMRK },     { 0, 0x10, INPCK },     { 0, 0x20, ISTRIP },
        { 0, 0x40, INLCR },     { 0, 0x80, IGNCR },     { 0, 0x100, ICRNL },
        { 0, 0x200, IUCLC },    { 0, 0x400, IXON },     { 0, 0x800, IXANY },
        { 0, 0x1000, IXOFF },   { 0, 0x2000, IMAXBEL }, { 0, 0x4000, IUTF8 },
        { 1, 0x1, OPOST },      { 1, 0x2, OLCUC },      { 1, 0x4, ONLCR },
        { 1, 0x8, OCRNL },      { 1, 0x10, ONOCR },     { 1, 0x20, ONLRET },
        { 1, 0x40, OFILL },     { 1, 0x80, OFDEL },     { 1, 0x1800, TAB3 },
        { 2, 0x10, CS6 },       { 2, 0x20, CS7 },       { 2, 0x40, CSTOPB },
        { 2, 0x80, CREAD },     { 2, 0x100, PARENB },   { 2, 0x200, PARODD },
        { 2, 0x400, HUPCL },    { 2, 0x800, CLOCAL },   { 2, 0x80000000u, CRTSCTS },
        { 3, 0x1, ISIG },       { 3, 0x2, ICANON },     { 3, 0x8, ECHO },
        { 3, 0x10, ECHOE },     { 3, 0x20, ECHOK },     { 3, 0x40, ECHONL },
        { 3, 0x80, NOFLSH },    { 3, 0x100, (uint32_t)TOSTOP },
        { 3, 0x200, ECHOCTL },  { 3, 0x400, ECHOPRT },  { 3, 0x800, ECHOKE },
        { 3, 0x1000, FLUSHO },  { 3, 0x4000, PENDIN },  { 3, 0x8000, IEXTEN },
        { 3, 0x10000, (uint32_t)EXTPROC },
    };
    uint32_t r = set ? t : 0;
    size_t i;
    for (i = 0; i < sizeof(v) / sizeof(v[0]); i++) {
        if (v[i].which != which || !v[i].h)
            continue;
        if (!set)
            r |= (t & v[i].h) == v[i].h ? v[i].l : 0;
        else if ((f & v[i].l) == v[i].l)
            r |= v[i].h;
        else
            r &= ~v[i].h;
    }
    return r;
}

/* The control characters: the place of Linux K (VINTR 0, VQUIT 1, and so
 * on) in c_cc of the system, or -1. */
static int bcn_tty_cc(int k)
{
    const uint8_t v[] = { VINTR, VQUIT, VERASE,   VKILL,    VEOF,    VTIME, VMIN, 255,  VSTART,
                          VSTOP, VSUSP, VEOL,     VREPRINT, VDISCARD, VWERASE, VLNEXT, VEOL2 };
    return k < (int)sizeof(v) && v[k] != 255 ? v[k] : -1;
}

/* Whether the system has the numbers of Linux: c_cc of Cosmopolitan then
 * has the byte c_line first. */
static int bcn_tty_same(void)
{
    return IsLinux() || IsWindows();
}

static int bcn_tty_get(int fd, struct bcn_ktermios *k)
{
    struct termios t;
    int i, h;
    memset(&t, 0, sizeof(t));
    if (tcgetattr(fd, &t))
        return -1;
    memset(k, 0, sizeof(*k));
    if (bcn_tty_same()) {
        k->iflag = t.c_iflag;
        k->oflag = t.c_oflag;
        k->cflag = t.c_cflag;
        k->lflag = t.c_lflag;
        memcpy(&k->line, t.c_cc, 20);
    } else {
        k->iflag = bcn_tty_flags(0, 0, t.c_iflag, 0);
        k->oflag = bcn_tty_flags(1, 0, t.c_oflag, 0);
        k->cflag = bcn_tty_flags(2, 0, t.c_cflag, 0);
        k->lflag = bcn_tty_flags(3, 0, t.c_lflag, 0);
        for (i = 0; i < 17; i++)
            if ((h = bcn_tty_cc(i)) >= 0)
                k->cc[i] = t.c_cc[h] == _POSIX_VDISABLE && i != 5 && i != 6 ? 0 : t.c_cc[h];
    }
    if (!IsLinux())
        k->cflag = (k->cflag & ~BCN_CBAUD) | bcn_tty_code((uint32_t)cfgetospeed(&t));
    k->ispeed = k->ospeed = bcn_tty_speed(k->cflag);
    return 0;
}

/* OPT: 0 TCSANOW, 1 TCSADRAIN, 2 TCSAFLUSH of Linux. */
static int bcn_tty_set(int fd, int opt, const struct bcn_ktermios *k)
{
    const int opts[] = { TCSANOW, TCSADRAIN, TCSAFLUSH };
    struct termios t;
    uint32_t speed;
    int i, h;
    if (opt < 0 || opt > 2) {
        errno = EINVAL;
        return -1;
    }
    memset(&t, 0, sizeof(t));
    if (tcgetattr(fd, &t))
        return -1;
    if (bcn_tty_same()) {
        t.c_iflag = k->iflag;
        t.c_oflag = k->oflag;
        t.c_cflag = k->cflag;
        t.c_lflag = k->lflag;
        memcpy(t.c_cc, &k->line, 20);
    } else {
        t.c_iflag = bcn_tty_flags(0, k->iflag, t.c_iflag, 1);
        t.c_oflag = bcn_tty_flags(1, k->oflag, t.c_oflag, 1);
        t.c_cflag = bcn_tty_flags(2, k->cflag, t.c_cflag, 1);
        t.c_lflag = bcn_tty_flags(3, k->lflag, t.c_lflag, 1);
        for (i = 0; i < 17; i++)
            if ((h = bcn_tty_cc(i)) >= 0)
                t.c_cc[h] = !k->cc[i] && i != 5 && i != 6 ? _POSIX_VDISABLE : k->cc[i];
        /* A speed that did not change stays as it is. */
        speed = bcn_tty_speed(k->cflag);
        if (speed && (k->cflag & BCN_CBAUD) != bcn_tty_code((uint32_t)cfgetospeed(&t))) {
            cfsetospeed(&t, speed);
            cfsetispeed(&t, speed);
        }
    }
    return tcsetattr(fd, opts[opt], &t);
}

/* tcflush() and tcflow() with the numbers of Linux. */
static int bcn_tty_flush(int fd, int q)
{
    const int v[] = { TCIFLUSH, TCOFLUSH, TCIOFLUSH };
    if (q < 0 || q > 2) {
        errno = EINVAL;
        return -1;
    }
    return tcflush(fd, v[q]);
}

static int bcn_tty_flow(int fd, int a)
{
    const int v[] = { TCOOFF, TCOON, TCIOFF, TCION };
    if (a < 0 || a > 3) {
        errno = EINVAL;
        return -1;
    }
    return tcflow(fd, v[a]);
}

/* ioctl() of Linux for a terminal: 1 and the result in *R, or 0 for
 * another request. */
static int bcn_tty_ioctl(int fd, unsigned long req, void *arg, long *r)
{
    struct bcn_ktermios k;
    switch (req) {
    case 0x5401:     /* TCGETS */
    case 0x802c542a: /* TCGETS2 */
        if (!(*r = bcn_tty_get(fd, &k)))
            memcpy(arg, &k, req == 0x5401 ? BCN_KTERMIOS : sizeof(k));
        return 1;
    case 0x5402:     /* TCSETS, TCSETSW and TCSETSF */
    case 0x5403:
    case 0x5404:
        memset(&k, 0, sizeof(k));
        memcpy(&k, arg, BCN_KTERMIOS);
        *r = bcn_tty_set(fd, (int)(req - 0x5402), &k);
        return 1;
    case 0x402c542b: /* TCSETS2, TCSETSW2 and TCSETSF2 */
    case 0x402c542c:
    case 0x402c542d:
        memcpy(&k, arg, sizeof(k));
        *r = bcn_tty_set(fd, (int)(req - 0x402c542b), &k);
        return 1;
    case 0x5409: /* TCSBRK: tcsendbreak() for 0, else tcdrain() */
        *r = arg ? tcdrain(fd) : tcsendbreak(fd, 0);
        return 1;
    case 0x540a: /* TCXONC */
        *r = bcn_tty_flow(fd, (int)(intptr_t)arg);
        return 1;
    case 0x540b: /* TCFLSH */
        *r = bcn_tty_flush(fd, (int)(intptr_t)arg);
        return 1;
    case 0x540f: /* TIOCGPGRP */
        if ((*r = tcgetpgrp(fd)) >= 0) {
            *(int *)arg = (int)*r;
            *r = 0;
        }
        return 1;
    case 0x5410: /* TIOCSPGRP */
        *r = tcsetpgrp(fd, *(const int *)arg);
        return 1;
    case 0x5413: /* TIOCGWINSZ: struct winsize has the same form */
        *r = ioctl(fd, TIOCGWINSZ, arg);
        return 1;
    case 0x5414: /* TIOCSWINSZ */
        *r = ioctl(fd, TIOCSWINSZ, arg);
        return 1;
    }
    return 0;
}

/* The functions of glibc and musl. */
static int bcn_glibc_tcgetattr(int fd, struct bcn_gtermios *g)
{
    struct bcn_ktermios k;
    if (bcn_tty_get(fd, &k))
        return -1;
    memset(g, 0, sizeof(*g));
    memcpy(g, &k, BCN_KTERMIOS);
    g->ispeed = g->ospeed = k.cflag & BCN_CBAUD;
    return 0;
}

static int bcn_glibc_tcsetattr(int fd, int opt, const struct bcn_gtermios *g)
{
    struct bcn_ktermios k;
    memset(&k, 0, sizeof(k));
    memcpy(&k, g, BCN_KTERMIOS);
    return bcn_tty_set(fd, opt, &k);
}

/* openpty(): struct winsize has the same form on each system. */
static int bcn_glibc_openpty(int *master, int *slave, char *name, const struct bcn_gtermios *g,
                             const struct winsize *w)
{
    if (openpty(master, slave, name, NULL, w))
        return -1;
    return g ? bcn_glibc_tcsetattr(*slave, 0, g) : 0;
}

static void bcn_glibc_cfmakeraw(struct bcn_gtermios *g)
{
    g->iflag &= ~0x5ebu; /* IGNBRK BRKINT PARMRK ISTRIP INLCR IGNCR ICRNL IXON */
    g->oflag &= ~0x1u;   /* OPOST */
    g->lflag &= ~0x804bu; /* ISIG ICANON ECHO ECHONL IEXTEN */
    g->cflag = (g->cflag & ~0x130u) | 0x30; /* CS8, and no PARENB */
    g->cc[6] = 1; /* VMIN */
    g->cc[5] = 0; /* VTIME */
}

static uint32_t bcn_glibc_cfgetspeed(const struct bcn_gtermios *g)
{
    return g->cflag & BCN_CBAUD;
}

static int bcn_glibc_cfsetospeed(struct bcn_gtermios *g, uint32_t code)
{
    if (code & ~BCN_CBAUD) {
        errno = EINVAL;
        return -1;
    }
    g->cflag = (g->cflag & ~BCN_CBAUD) | code;
    g->ospeed = code;
    return 0;
}

/* The speed 0 of the input is the speed of the output. */
static int bcn_glibc_cfsetispeed(struct bcn_gtermios *g, uint32_t code)
{
    if (code && bcn_glibc_cfsetospeed(g, code))
        return -1;
    g->ispeed = code;
    return 0;
}

/* A code, or a speed as a number. */
static int bcn_glibc_cfsetspeed(struct bcn_gtermios *g, uint32_t s)
{
    if ((s & ~BCN_CBAUD) || bcn_tty_speed(bcn_tty_code(s)) == s)
        s = bcn_tty_code(s);
    return bcn_glibc_cfsetispeed(g, s) || bcn_glibc_cfsetospeed(g, s) ? -1 : 0;
}
