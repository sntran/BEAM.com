/* Thread-local variables in the object that scripts/rust_link.sh makes
 * (tests/cosmo/rust_link_check.sh). The compiler gets the address of
 * rust_link_shared in the general dynamic form, and the addresses of the
 * two static variables in the local dynamic form, as LLVM does for Rust. */
_Thread_local int rust_link_shared = 1;
static _Thread_local int first = 20, zero;

/* Gives 21, 23, 25... in each thread. */
int rust_link_tls(void)
{
    int n = rust_link_shared + first + zero;

    rust_link_shared++;
    zero++;
    return n;
}
