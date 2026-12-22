/* TinyCC links crti.o into each shared library (scripts/tcc.sh). The name
 * tells the loader of beam.com that the code does not use the register
 * x18 (bcn_is_so() of c_src/cosmo/beam_com_nif_so.c): macOS on Apple
 * silicon can change x18 at any time. TinyCC never uses x18. */
const int beam_com_no_x18 = 1;
