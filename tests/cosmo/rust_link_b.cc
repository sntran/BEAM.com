// An object of another static NIF, in an archive after the object of
// scripts/rust_link.sh, as libheif in vix.a (tests/cosmo/rust_link_check.sh).
#include "rust_link_box.h"

extern "C" int rust_link_b(void) {
    Box<int> *b = new Box<int>(2);
    int v = b->get();
    delete b;
    return v;
}
