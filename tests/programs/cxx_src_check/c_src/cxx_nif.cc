// The parts of C++ that a compiler, its library, the linker and the loader
// of beam.com must do together: exceptions, the order of the constructors,
// threads and their data, the streams, the files, and the language of C++20.
// run() gives a list {Name, Text}, and cxx_src_check.ex has the texts.
#include <erl_nif.h>

#include <any>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <coroutine>
#include <cstring>
#include <cxxabi.h>
#include <exception>
#include <filesystem>
#include <format>
#include <fstream>
#include <future>
#include <iomanip>
#include <iostream>
#include <map>
#include <memory>
#include <mutex>
#include <random>
#include <regex>
#include <shared_mutex>
#include <sstream>
#include <stdexcept>
#include <string>
#include <thread>
#include <typeinfo>
#include <unordered_map>
#include <variant>
#include <vector>

using std::to_string;
using namespace std::chrono_literals;

// --- the constructors run in the order of their priorities ---

static char order[8];
static volatile int order_count;  // volatile: not at the time of the compilation

struct Early {
    Early(char c)
    {
        int n = order_count;
        order[n] = c;
        order_count = n + 1;
    }
};
__attribute__((init_priority(300))) static Early third('c');
static Early last('d');
__attribute__((init_priority(200))) static Early second('b');
__attribute__((init_priority(150))) static Early first('a');

// --- exceptions ---

struct Guard {
    int &count;
    ~Guard() { count++; }
};

static void deep(int level, int &count)
{
    Guard guard{count};
    if (level == 0)
        throw std::out_of_range("deep");
    deep(level - 1, count);
}

static std::string exceptions()
{
    int count = 0;
    std::string text;

    try {
        deep(20, count);
    } catch (const std::logic_error &e) {
        text = e.what() + (" " + to_string(count));
    }
    try {
        try {
            throw 5;
        } catch (int i) {
            std::throw_with_nested(std::runtime_error("nested " + to_string(i)));
        }
    } catch (const std::exception &e) {
        try {
            std::rethrow_if_nested(e);
        } catch (int i) {
            text += std::string(", ") + e.what() + " in " + to_string(i);
        }
    }
    return text;
}

static std::string other_thread()
{
    std::exception_ptr error;
    std::string text = "none";

    try {
        std::vector<int>().at(1);
    } catch (...) {
        error = std::current_exception();
    }
    std::thread([&] {
        try {
            std::rethrow_exception(error);
        } catch (const std::out_of_range &) {
            text = "out_of_range";
        }
    }).join();
    return text;
}

static const char *volatile kept;  // so that the compiler keeps the vector

static std::string no_memory()
{
    try {
        std::vector<char> large(size_t(1) << 62);
        kept = large.data();
    } catch (const std::bad_alloc &) {
        return "bad_alloc";
    }
    return "none";
}

// --- classes ---

struct Base {
    virtual ~Base() {}
    virtual int id() const { return 1; }
};
struct Left : virtual Base {
    int id() const override { return 2; }
};
struct Right : virtual Base {};
struct Both : Left, Right {
    int id() const override { return 3; }
};

static std::string classes()
{
    std::unique_ptr<Base> both(new Both);
    Base plain;
    std::string text = to_string(dynamic_cast<Left *>(dynamic_cast<Right *>(both.get()))->id());
    int status;
    const Base &object = *both;
    char *name = abi::__cxa_demangle(typeid(object).name(), nullptr, nullptr, &status);

    text = text + " " + name;
    free(name);
    try {
        (void)dynamic_cast<Left &>(plain);
    } catch (const std::bad_cast &) {
        text += " bad_cast";
    }
    return text;
}

// --- threads ---

static std::atomic<int> gone{0};
struct Local {
    int n = 5;
    ~Local() { gone += n; }
};
static thread_local Local local;
static thread_local int counter = 10;

static std::string threads()
{
    std::vector<std::thread> all;
    std::mutex mutex;
    std::condition_variable changed;
    std::atomic<long> total{0};
    int ready = 0;

    gone = 0;
    for (int i = 0; i < 8; i++)
        all.emplace_back([&, i] {
            local.n = i;
            counter += i;
            std::unique_lock lock(mutex);
            ready++;
            changed.notify_all();
            changed.wait(lock, [&] { return ready == 8; });
            total += counter;
        });
    for (auto &t : all)
        t.join();
    // The destructor of each thread_local ran before the end of join().
    return to_string(total) + " " + to_string(gone) + " " + to_string(counter);
}

// Four threads use a function-local static for the first time, all at once:
// one of them makes it, and the others wait. The runtime of C++ asks for the
// number of the thread, to find a constructor that uses its own object.
static std::atomic<int> made{0};

struct Slow {
    int n;
    Slow()
    {
        std::this_thread::sleep_for(50ms);
        n = ++made;
    }
};

static int slow()
{
    static Slow object;
    return object.n;
}

static std::string first_use()
{
    std::vector<std::thread> all;
    std::atomic<int> total{0};

    for (int i = 0; i < 4; i++)
        all.emplace_back([&] { total += slow(); });
    for (auto &t : all)
        t.join();
    return to_string(total) + " " + to_string(made);
}

static std::string waits()
{
    std::mutex mutex;
    std::unique_lock lock(mutex);
    std::condition_variable never;
    std::atomic<int> flag{0};
    std::shared_timed_mutex shared;
    std::shared_lock reader(shared);
    auto start = std::chrono::steady_clock::now();
    // C++ lets one wait end early. With a condition, wait_for() waits again.
    std::string text = never.wait_for(lock, 20ms, [] { return false; }) ? "none" : "timeout";

    if (std::chrono::steady_clock::now() - start < 20ms)
        text += " early";
    std::thread writer([&] {
        std::this_thread::sleep_for(5ms);
        flag = 1;
        flag.notify_all();
    });
    flag.wait(0);
    writer.join();
    text += shared.try_lock_for(1ms) ? " locked" : " shared";
    auto result = std::async(std::launch::async, []() -> int { throw std::range_error("async"); });
    try {
        result.get();
    } catch (const std::range_error &e) {
        text += std::string(" ") + e.what();
    }
    return text;
}

// --- the library ---

static std::string streams()
{
    std::ostringstream out;
    double d;
    int i;

    std::cout << std::flush;
    std::istringstream("2.5e3 77") >> d >> i;
    out << std::hex << std::showbase << 255 << ' ' << std::fixed << std::setprecision(3) << 3.14159
        << ' ' << std::setw(6) << std::setfill('*') << std::dec << 42 << ' ' << d + i << ' '
        << std::format("{:>4}|{:<4}|{:#x}|{}", 42, "ab", 255, 1e100);
    return out.str();
}

static std::string files(const std::string &dir)
{
    namespace fs = std::filesystem;
    fs::path top = fs::path(dir) / "cxx_src_check.dir", file = top / "a" / "file.txt";
    std::error_code error;
    std::string word;
    int number, count = 0;

    fs::remove_all(top);
    fs::create_directories(top / "a" / "b");
    std::ofstream(file) << "hello\n" << 12;
    std::ifstream(file) >> word >> number;
    for (auto &entry : fs::recursive_directory_iterator(top))
        count += entry.exists();
    fs::file_size(top / "none", error);
    word += " " + to_string(number) + " " + to_string(count) + " " + to_string(fs::file_size(file));
    word += error == std::errc::no_such_file_or_directory ? " none" : " " + error.message();
    fs::remove_all(top);
    return word + (fs::exists(top) ? " still there" : "");
}

static std::string library()
{
    std::string text = "key=value42";
    std::smatch match;
    std::mt19937 fixed(42);
    std::random_device random;
    std::unordered_map<std::string, int> map;
    std::variant<int, std::string> variant = text;

    std::regex_match(text, match, std::regex("(\\w+)=([a-z]+)(\\d+)"));
    for (int i = 0; i < 1000; i++)
        map["k" + to_string(i)] = i;
    text = match[2].str() + " " + to_string(fixed()) + " " + to_string(map["k999"] + map.size());
    text += random() != random() || random() != random() ? " random" : " not random";
    text += std::visit([](auto &x) { return sizeof(x) > sizeof(int) ? " string" : " int"; }, variant);
    try {
        std::any_cast<long>(std::any(5));
    } catch (const std::bad_any_cast &) {
        text += " bad_any_cast";
    }
    return text;
}

// The functions of C and of compiler-rt that the library calls: the numbers
// of wide text and of a long double, lgamma_r(), and the locks of an atomic
// structure that no CPU changes in one step.
static std::string c_library()
{
    struct Large {
        long x[4];
    };
    std::atomic<Large> large(Large{{1, 2, 3, 4}});
    Large old = large.load();
    std::mt19937 fixed(42);
    std::binomial_distribution<int> binomial(1000, 0.5);
    std::string text = to_string(std::stof(L"2.5x") + std::stod(L" -1e2"));
    int sum = 0;

    text += std::stold("0.1") == 0.1L ? " 0.1" : " not 0.1";
    text += std::to_wstring(1.5) == L"1.500000" ? " wide" : " not wide";
    for (int i = 0; i < 100; i++)
        sum += binomial(fixed);
    text += sum > 49000 && sum < 51000 ? " binomial" : " not binomial";
    text += large.compare_exchange_strong(old, Large{{5, 6, 7, 8}}) ? " exchanged " : " kept ";
    return text + to_string(large.load().x[3]);
}

// --- the language ---

struct Numbers {
    struct promise_type {
        int value = 0;
        Numbers get_return_object()
        {
            return {std::coroutine_handle<promise_type>::from_promise(*this)};
        }
        std::suspend_always initial_suspend() { return {}; }
        std::suspend_always final_suspend() noexcept { return {}; }
        std::suspend_always yield_value(int x)
        {
            value = x;
            return {};
        }
        void return_void() {}
        void unhandled_exception() { throw; }
    };
    std::coroutine_handle<promise_type> handle;
    ~Numbers() { handle.destroy(); }
};

static Numbers count_to(int n)
{
    for (int i = 1; i <= n; i++)
        co_yield i;
    throw std::logic_error("end");
}

template <class T>
concept Number = std::is_arithmetic_v<T>;

static auto sum(Number auto... x) { return (x + ...); }

template <int N>
struct Factorial {
    static constexpr long value = N * Factorial<N - 1>::value;
};
template <>
struct Factorial<0> {
    static constexpr long value = 1;
};

static std::string language()
{
    std::string text;
    Numbers numbers = count_to(3);
    unsigned __int128 big = 1;

    try {
        for (numbers.handle.resume();; numbers.handle.resume())
            text += to_string(numbers.handle.promise().value);
    } catch (const std::logic_error &e) {
        text += e.what();
    }
    for (int i = 0; i < 30; i++)
        big *= 13;
    text += " " + to_string(int(sum(1, 2.5, 3))) + " " + to_string(Factorial<10>::value);
    text += " " + to_string((unsigned long long)(big >> 64)) + " " +
            to_string((unsigned long long)(big / 1000000007 % 1000000000));
    return text + " " + to_string(int((long double)big / 7 / 1e30L));
}

// --- the NIF ---

static ERL_NIF_TERM text_term(ErlNifEnv *env, const std::string &text)
{
    ERL_NIF_TERM term;
    memcpy(enif_make_new_binary(env, text.size(), &term), text.data(), text.size());
    return term;
}

static ERL_NIF_TERM run(ErlNifEnv *env, int argc, const ERL_NIF_TERM argv[])
{
    ErlNifBinary dir;

    if (argc != 1 || !enif_inspect_binary(env, argv[0], &dir))
        return enif_make_badarg(env);
    std::string top(reinterpret_cast<char *>(dir.data), dir.size);
    std::map<std::string, std::function<std::string()>> parts = {
        {"constructors", [] { return std::string(order); }},
        {"exceptions", exceptions},
        {"exception_ptr", other_thread},
        {"no_memory", no_memory},
        {"classes", classes},
        {"threads", threads},
        {"first_use", first_use},
        {"waits", waits},
        {"streams", streams},
        {"files", [&] { return files(top); }},
        {"library", library},
        {"c_library", c_library},
        {"language", language},
    };
    ERL_NIF_TERM list = enif_make_list(env, 0);
    for (auto &[name, part] : parts) {
        std::string text;
        try {
            text = part();
        } catch (const std::exception &e) {
            text = std::string("error: ") + e.what();
        }
        list = enif_make_list_cell(
            env, enif_make_tuple2(env, enif_make_atom(env, name.c_str()), text_term(env, text)), list);
    }
    return list;
}

static ErlNifFunc functions[] = {{"run", 1, run, ERL_NIF_DIRTY_JOB_IO_BOUND}};

ERL_NIF_INIT(Elixir.CxxSrcCheck.Nif, functions, nullptr, nullptr, nullptr, nullptr)
