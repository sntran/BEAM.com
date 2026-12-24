# The versions of the C++ compiler that beam.com downloads (scripts/cxx.sh):
# the clang of cosmocc, and the sources of its release of LLVM for the
# headers and for libc++. The headers of musl are the ones of
# scripts/tcc_pins.sh.
LLVM_VERSION=19.1.0
CLANG_SHA256=fb03ed8f70a3a58e5843097d3a3205d510eec94d023252460576871daa3612fa
LIBCXX_SHA256=99b3020a8b2134a2efc0c26e2ef9b1f07003f65330fa8eb9c2458f14bbf32f39
LIBCXXABI_SHA256=0108a40b18d586a4706c03d8eeb78714a242e64ed930aeb74a0574e1c6668a6d
COMPILER_RT_SHA256=808b858e93b0bbae4002e13dcbe8bee850c514a58cbfb63b03d8b465ba95a3de
CLANG_SOURCE_SHA256=03c3be44ff8e602213222fb99645c239965623d2bf2a6e4d210249520112377e
# The two files of scripts/cxx.sh, assets of the prerelease cxx. A release of
# BEAM.com always needs the files that it was made with, so a file never
# changes: after a change of the script or of a version above, count
# CXX_VERSION up, and take the values that scripts/cxx.sh prints.
CXX_VERSION=19.1.0-1
CXX_URL=https://github.com/sntran/BEAM.com/releases/download/cxx
CXX_SIZE_X86_64=19975560
CXX_SHA256_X86_64=8d48fe41f9fb32e949a88cc283ef20515224ca174c320b26f49801e4fd2dae5a
CXX_SIZE_AARCH64=19447131
CXX_SHA256_AARCH64=f36be498cc6e916a897e77c33ba94d999c089ccbadec42d0059e5b9d66bab4d1
