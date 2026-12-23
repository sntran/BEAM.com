/* A part of the runtime library of TinyCC in beam.com (scripts/tcc.sh).
 * GCC and Clang put the code of these functions into the caller, and
 * TinyCC calls them. The program does not have them as functions. */
int abs(int x) { return x < 0 ? -x : x; }
long labs(long x) { return x < 0 ? -x : x; }
long long llabs(long long x) { return x < 0 ? -x : x; }
