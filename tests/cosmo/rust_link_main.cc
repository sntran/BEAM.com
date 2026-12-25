// The program of tests/cosmo/rust_link_check.sh. Each call goes through
// the vtable of Box<int>: rust_link_check.sh compiles with -O0, so the
// compiler does not call Box<int>::get() directly.
#include <pthread.h>
#include <stdio.h>

extern "C" int rust_link_a(void);
extern "C" int rust_link_b(void);
extern "C" int rust_link_tls(void);

// The sum of three calls of rust_link_tls(): 21 + 23 + 25, when the thread
// has its own variables.
static void *tls_sum(void *) {
    return (void *)(long)(rust_link_tls() + rust_link_tls() + rust_link_tls());
}

int main(void) {
    int a = rust_link_a();
    int b = rust_link_b();
    pthread_t thread;
    void *sum = nullptr;
    if (a != 1 || b != 2) {
        printf("rust_link_check: a %d, b %d, not 1 and 2\n", a, b);
        return 1;
    }
    long own = (long)tls_sum(nullptr);
    if (pthread_create(&thread, nullptr, tls_sum, nullptr) || pthread_join(thread, &sum) ||
        own != 69 || (long)sum != 69) {
        printf("rust_link_check: thread-local sums %ld and %ld, not 69\n", own, (long)sum);
        return 1;
    }
    printf("rust_link_check: ok\n");
    return 0;
}
