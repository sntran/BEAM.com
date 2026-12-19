/*
 * cxx_probe: a NIF library of Linux in C++, built with g++ against the
 * libstdc++.so.6 of GCC, which goes into the folder of the NIF
 * (tests/cosmo/cxx_probe.sh). The loader of the libraries of Linux
 * (c_src/cosmo/beam_com_nif_so.c) loads libstdc++.so.6 before the NIF,
 * and gives libstdc++ the names of glibc that it needs.
 *
 * cxx() gives one bit for each part of libstdc++ that works. An
 * exception of a part gives 0 for that part. With no ERTS
 * (tests/cosmo/nif_so_check.c -c cxx), it gives the same value as an
 * integer:
 *
 *   1      strings, a vector and std::to_string()
 *   2      an exception of the NIF, caught in the NIF
 *   4      an exception of libstdc++ (std::out_of_range of at())
 *   8      a string stream with a double
 *   16     std::thread
 *   32     a mutex and a condition variable between two threads
 *   64     thread_local with a destructor, in another thread
 *   128    std::regex (the ctype of the locale)
 *   256    a wide string stream, and the classic locale
 *   512    an exception_ptr from another thread, and std::async()
 *   1024   std::filesystem, with space(), in a new folder of the current
 *          folder
 *   2048   std::format() and std::to_chars() of a double
 *   4096   std::cout, std::chrono, and std::random_device of
 *          getentropy() and arc4random()
 *   8192   std::float128_t: std::from_chars(), std::to_chars() and a
 *          comparison (__float128 on x86_64, long double on aarch64)
 *   16384  std::locale(""), a named locale and std::locale("C"): the
 *          formats of the C locale
 *   32768  timed waits with the clocks of Linux: a condition variable, a
 *          timed mutex, a shared timed mutex, a semaphore, and
 *          pthread_cond_timedwait() on CLOCK_MONOTONIC with ETIMEDOUT
 *   65536  std::latch, std::barrier, std::atomic::wait(), and the waits
 *          of a std::future on the steady and the system clocks
 *   131072 std::ofstream and std::ifstream
 *
 * All the parts give 262143.
 */
#include <atomic>
#include <barrier>
#include <cerrno>
#include <charconv>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <format>
#include <future>
#include <fstream>
#include <iostream>
#include <latch>
#include <locale>
#include <map>
#include <mutex>
#include <random>
#include <pthread.h>
#include <regex>
#include <semaphore>
#include <shared_mutex>
#include <sstream>
#include <stdexcept>
#include <stdfloat>
#include <string>
#include <thread>
#include <vector>
#include <unistd.h>

extern "C" {
typedef unsigned long term;
term enif_make_int(void *, int);
}

namespace {

struct counter {
    std::atomic<int> *n;
    ~counter() { (*n)++; }
};
thread_local std::string tl_name = "main";
std::atomic<int> calls{0};

int strings()
{
    std::vector<std::string> v;
    for (int i = 0; i < 100; i++)
        v.push_back(std::to_string(i));
    return v[42] == "42" && v.size() == 100;
}

int own_exception()
{
    try {
        throw std::runtime_error("boom");
    } catch (const std::exception &e) {
        return std::string(e.what()) == "boom";
    }
    return 0;
}

int library_exception()
{
    std::vector<int> v(3);
    try {
        (void)v.at(1000);
    } catch (const std::out_of_range &) {
        return 1;
    }
    return 0;
}

int string_stream()
{
    std::ostringstream os;
    os << "x=" << 3.5 << ' ' << 42;
    return os.str() == "x=3.5 42";
}

int thread()
{
    int r = 0;
    std::thread t([&] { r = 7; });
    t.join();
    return r == 7;
}

int condition()
{
    std::mutex m;
    std::condition_variable cv;
    bool ready = false;
    int got = 0;
    std::thread t([&] {
        std::unique_lock<std::mutex> l(m);
        cv.wait(l, [&] { return ready; });
        got = 9;
    });
    {
        std::lock_guard<std::mutex> l(m);
        ready = true;
    }
    cv.notify_one();
    t.join();
    return got == 9;
}

int thread_locals()
{
    std::atomic<int> dtors{0};
    std::thread t([&dtors] {
        static thread_local counter c{&dtors};
        (void)c;
        tl_name = "other";
    });
    t.join();
    return dtors == 1 && tl_name == "main";
}

int regex()
{
    std::regex re("([a-z]+)-([0-9]+)");
    std::smatch m;
    std::string s = "abc-123";
    return std::regex_match(s, m, re) && m[2] == "123" &&
           std::regex_replace(std::string("a1b22"), std::regex("[0-9]+"), "#") == "a#b#";
}

int wide()
{
    std::wostringstream os;
    os << L"n=" << 42 << L" " << std::uppercase << std::hex << 255;
    return os.str() == L"n=42 FF" && std::isalpha('a', std::locale::classic()) &&
           std::toupper(L'q', std::locale::classic()) == L'Q';
}

int far_exception()
{
    std::exception_ptr p;
    std::thread t([&] {
        try {
            throw std::logic_error("far");
        } catch (...) {
            p = std::current_exception();
        }
    });
    t.join();
    auto f = std::async(std::launch::async, [] { return 6 * 7; });
    try {
        std::rethrow_exception(p);
    } catch (const std::logic_error &e) {
        return std::string(e.what()) == "far" && f.get() == 42;
    }
    return 0;
}

int filesystem()
{
    namespace fs = std::filesystem;
    std::error_code ec;
    fs::path dir = "cxx_probe-" + std::to_string(getpid()) + "-" + std::to_string(++calls);
    fs::remove_all(dir, ec);
    fs::create_directories(dir / "a" / "b", ec);
    if (FILE *f = std::fopen((dir / "a" / "f.txt").c_str(), "w")) {
        std::fputs("hello", f);
        std::fclose(f);
    }
    auto size = fs::file_size(dir / "a" / "f.txt", ec);
    int n = 0;
    for (auto &e : fs::recursive_directory_iterator(dir, ec)) {
        (void)e;
        n++;
    }
    auto sp = fs::space(dir, ec);
    bool space_ok = !ec && sp.capacity > 0;
    fs::remove_all(dir, ec);
    return size == 5 && n == 3 && space_ok && !fs::exists(dir);
}

int format()
{
    std::map<std::string, double> m{{"pi", 3.14159}};
    char b[32];
    auto r = std::to_chars(b, b + sizeof b, 0.1);
    return std::format("{}:{:.2f}:{:>4}", "pi", m["pi"], 7) == "pi:3.14:   7" &&
           std::string(b, r.ptr) == "0.1";
}

int misc()
{
    auto t0 = std::chrono::steady_clock::now();
    std::cout << "cxx_probe: std::cout" << std::endl;
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
    auto t1 = std::chrono::steady_clock::now();
    // The sources of the loader: the default source of x86_64 is RDRAND,
    // which failed under the x86_64 emulation of Windows on ARM64.
    std::random_device e("getentropy"), r("arc4random");
    unsigned a = e(), b = e(), c = r(), d = r();
    return t1 > t0 && std::cout.good() && !(a == b && c == d);
}

int float128()
{
#if defined(__STDCPP_FLOAT128_T__)
    std::float128_t x = 0, y = 1.5f128;
    const char s[] = "1.5";
    char b[64];
    auto r = std::from_chars(s, s + 3, x);
    auto w = std::to_chars(b, b + sizeof b, y * 2);
    return r.ec == std::errc() && x == y && x < 2 && x >= 1 && std::string(b, w.ptr) == "3";
#else
    return 0;
#endif
}

int locales()
{
    // Each locale is the C locale: the locale of the environment (LANG)
    // and a named locale give the formats of the C locale.
    try {
        std::locale e(""), n("en_US.UTF-8"), c("C");
        int ok = 1;
        for (const std::locale &l : { e, n, c }) {
            std::ostringstream os;
            std::wostringstream ws;
            os.imbue(l);
            ws.imbue(l);
            os << 1234567 << ' ' << 3.5;
            ws << 2.5;
            ok &= os.str() == "1234567 3.5" && ws.str() == L"2.5" &&
                  std::use_facet<std::numpunct<char>>(l).decimal_point() == '.';
        }
        return ok;
    } catch (...) {
        return 0;
    }
}

using namespace std::chrono_literals;

// The time of F: at least 30 ms, and less than 2 s.
template <class F> bool waits_30ms(F f)
{
    auto t0 = std::chrono::steady_clock::now();
    bool timed_out = f();
    auto dt = std::chrono::steady_clock::now() - t0;
    return timed_out && dt >= 30ms && dt < 2s;
}

int timed_waits()
{
    int ok = 1;
    std::mutex m;
    std::condition_variable cv;
    {
        std::unique_lock<std::mutex> l(m);
        ok &= waits_30ms([&] { return !cv.wait_for(l, 30ms, [] { return false; }); });
    }
    std::timed_mutex tm;
    std::shared_timed_mutex sm;
    tm.lock();
    sm.lock();
    std::thread t([&] {
        ok &= waits_30ms([&] { return !tm.try_lock_for(30ms); });
        ok &= waits_30ms([&] { return !sm.try_lock_shared_for(30ms); });
    });
    t.join();
    tm.unlock();
    sm.unlock();
    std::counting_semaphore<4> sem(0);
    ok &= waits_30ms([&] { return !sem.try_acquire_for(30ms); });
    // The C interface: a condition variable on CLOCK_MONOTONIC, and the
    // numbers of Linux in the results.
    pthread_condattr_t ca;
    pthread_cond_t c;
    pthread_mutex_t pm = PTHREAD_MUTEX_INITIALIZER;
    clockid_t id = -1;
    pthread_condattr_init(&ca);
    ok &= pthread_condattr_setclock(&ca, CLOCK_MONOTONIC) == 0;
    ok &= pthread_condattr_getclock(&ca, &id) == 0 && id == CLOCK_MONOTONIC;
    pthread_cond_init(&c, &ca);
    pthread_mutex_lock(&pm);
    ok &= waits_30ms([&] {
        struct timespec abs;
        clock_gettime(CLOCK_MONOTONIC, &abs);
        abs.tv_nsec += 30000000;
        if (abs.tv_nsec >= 1000000000)
            abs.tv_sec++, abs.tv_nsec -= 1000000000;
        int r;
        while ((r = pthread_cond_timedwait(&c, &pm, &abs)) == 0)
            ;
        return r == ETIMEDOUT;
    });
    std::thread t2([&] { ok &= pthread_mutex_trylock(&pm) == EBUSY; });
    t2.join();
    pthread_mutex_unlock(&pm);
    pthread_cond_destroy(&c);
    pthread_condattr_destroy(&ca);
    return ok;
}

int waits()
{
    std::latch lt(3);
    std::barrier br(3);
    std::atomic<int> n{0}, w{0};
    std::thread a([&] { lt.count_down(); br.arrive_and_wait(); n++; });
    std::thread b([&] { lt.count_down(); br.arrive_and_wait(); n++; });
    lt.count_down();
    lt.wait();
    br.arrive_and_wait();
    a.join();
    b.join();
    std::thread c([&] { w = 1; w.notify_one(); });
    w.wait(0);
    c.join();
    std::promise<int> p1, p2;
    auto f1 = p1.get_future(), f2 = p2.get_future();
    bool steady = f1.wait_for(20ms) == std::future_status::timeout;
    bool system =
        f2.wait_until(std::chrono::system_clock::now() + 20ms) == std::future_status::timeout;
    std::thread d([&] { std::this_thread::sleep_for(10ms); p1.set_value(1); p2.set_value(2); });
    bool ready = f1.wait_for(2s) == std::future_status::ready &&
                 f2.wait_until(std::chrono::system_clock::now() + 2s) == std::future_status::ready;
    d.join();
    return n == 2 && w == 1 && steady && system && ready && f1.get() == 1 && f2.get() == 2;
}

int file_streams()
{
    std::string path =
        "cxx_probe-" + std::to_string(getpid()) + "-" + std::to_string(++calls) + ".txt";
    {
        std::ofstream o(path);
        o << "line1\n2.5e3 42\n";
    }
    std::ifstream i(path);
    std::string s;
    double d = 0;
    int k = 0;
    std::getline(i, s);
    i >> d >> k;
    i.seekg(0);
    auto pos = i.tellg();
    i.close();
    std::remove(path.c_str());
    return s == "line1" && d == 2500 && k == 42 && pos == 0;
}

term cxx(void *env, int, const term *)
{
    int (*parts[])() = { strings,  own_exception, library_exception, string_stream, thread,
                         condition, thread_locals, regex,             wide,          far_exception,
                         filesystem, format,       misc,              float128,      locales,
                         timed_waits, waits,       file_streams };
    int bits = 0;
    for (unsigned i = 0; i < sizeof parts / sizeof parts[0]; i++) {
        int ok = 0;
        try {
            ok = parts[i]();
        } catch (...) {
            // The bit of the part stays 0.
        }
        if (ok)
            bits |= 1 << i;
    }
    return env ? enif_make_int(env, bits) : (term)bits;
}

/* ErlNifFunc and ErlNifEntry of erl_nif.h, NIF 2.16. */
struct func {
    const char *name;
    unsigned arity;
    term (*fptr)(void *, int, const term *);
    unsigned flags;
};
func funcs[] = { { "cxx", 0, cxx, 0 } };
struct {
    int major, minor;
    const char *name;
    int n;
    func *f;
    void *load, *reload, *upgrade, *unload;
    const char *vm;
    unsigned options;
    unsigned long sizeof_init;
    const char *min_erts;
} entry = { 2, 16, "cxx_probe", 1, funcs, nullptr, nullptr, nullptr, nullptr, "beam.vanilla", 1, 40,
            "erts-14.0" };

} // namespace

extern "C" void *nif_init(void)
{
    return &entry;
}
