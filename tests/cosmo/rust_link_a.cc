// The object that scripts/rust_link.sh makes, with the one global name
// rust_link_a, as the Rust NIF of ex_pdfium (tests/cosmo/rust_link_check.sh).
#include "rust_link_box.h"

extern "C" int rust_link_a(void) {
    Box<int> *b = new Box<int>(1);
    int v = b->get();
    delete b;
    return v;
}
