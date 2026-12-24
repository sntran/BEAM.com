// The program of tests/cosmo/rust_link_check.sh. Each call goes through
// the vtable of Box<int>: rust_link_check.sh compiles with -O0, so the
// compiler does not call Box<int>::get() directly.
#include <stdio.h>

extern "C" int rust_link_a(void);
extern "C" int rust_link_b(void);

int main(void) {
    int a = rust_link_a();
    int b = rust_link_b();
    if (a != 1 || b != 2) {
        printf("rust_link_check: a %d, b %d, not 1 and 2\n", a, b);
        return 1;
    }
    printf("rust_link_check: ok\n");
    return 0;
}
