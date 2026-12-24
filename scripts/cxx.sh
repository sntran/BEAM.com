#!/bin/sh
# scripts/cxx.sh COSMOCC WORK OUT: makes the C++ compiler that beam.com
# downloads for C++ code of NIFs (src/beam_com/beam_com_cxx.erl).
#
# OUT gets two files, cxx-VERSION-x86_64.tar.zst and
# cxx-VERSION-aarch64.tar.zst, one for the computers of each CPU. Each one
# compiles for both CPUs:
#
#   bin/clang.com     the clang of cosmocc, only the half for the CPU of the
#                     computer (scripts/ape_half.py). It runs on each system
#   etc/ARCH-c.cfg, etc/ARCH-c++.cfg   the options of clang for C and C++ code
#                     of a CPU
#   include/c++       the headers of libc++
#   include/clang     the headers of clang (stddef.h, immintrin.h, ...)
#   include/generic, include/ARCH   the headers of musl for the CPU
#   include/compat    small headers that some packages use (c_src/tcc/compat)
#   lib/ARCH/libc++.a libc++, libc++abi and the functions of compiler-rt
#   licenses/
#
# The code of aarch64 does not use x18, so it also runs on Apple silicon.
# The linker is the one of TinyCC (scripts/tcc.sh): clang makes only object
# files. A NIF has its own copy of libc++, so it needs no library of the
# computer. The same inputs give the same files.
#
# COSMOCC: the folder of cosmocc. WORK: the folder of the sources and the
# objects. The sources have a fixed SHA-256 (scripts/cxx_pins.sh).
set -eu
root=$(cd "$(dirname "$0")/.." && pwd)
# shellcheck source=scripts/cxx_pins.sh
. "$root/scripts/cxx_pins.sh"
mkdir -p "$2" "$3"
cosmocc=$(cd "$1" && pwd)
work=$(cd "$2" && pwd)
out=$(cd "$3" && pwd)
jobs=$(nproc 2> /dev/null || echo 4)

clang=$cosmocc/libexec/clang
got=$(sha256sum "$clang" | cut -d' ' -f1)
[ "$got" = "$CLANG_SHA256" ] || { echo "$0: $clang is another file: $got" >&2; exit 1; }

# llvm NAME SHA256 PATH...: the paths of a source of LLVM, in WORK/NAME, with
# patches/llvm/NAME.patch.
llvm() {
    name=$1 sum=$2 file=$1-$LLVM_VERSION.src
    shift 2
    [ ! -d "$work/$name" ] || return 0
    curl -fsSL --retry 3 --retry-all-errors --max-time 300 -o "$work/$file.tar.xz" \
        "https://github.com/llvm/llvm-project/releases/download/llvmorg-$LLVM_VERSION/$file.tar.xz"
    got=$(sha256sum "$work/$file.tar.xz" | cut -d' ' -f1)
    [ "$got" = "$sum" ] || { echo "$0: bad SHA-256 of $file.tar.xz: $got" >&2; exit 1; }
    for p in "$@"; do
        set -- "$@" "$file/$p"
        shift
    done
    rm -rf "${work:?}/source.tmp"
    mkdir "$work/source.tmp"
    tar -xJf "$work/$file.tar.xz" -C "$work/source.tmp" --strip-components=1 "$@"
    [ ! -f "$root/patches/llvm/$name.patch" ] ||
        patch -s -p1 -d "$work/source.tmp" < "$root/patches/llvm/$name.patch"
    mv "$work/source.tmp" "$work/$name"
    rm -f "${work:?}/$file.tar.xz"
}
# The zstd of the files, from its source: another version of zstd writes
# other bytes.
if [ ! -x "$work/zstd/programs/zstd" ]; then
    curl -fsSL --retry 3 --retry-all-errors --max-time 300 -o "$work/zstd.tar.gz" \
        "https://github.com/facebook/zstd/releases/download/v$ZSTD_VERSION/zstd-$ZSTD_VERSION.tar.gz"
    got=$(sha256sum "$work/zstd.tar.gz" | cut -d' ' -f1)
    [ "$got" = "$ZSTD_SHA256" ] || { echo "$0: bad SHA-256 of zstd-$ZSTD_VERSION.tar.gz: $got" >&2; exit 1; }
    rm -rf "${work:?}/zstd"
    mkdir "$work/zstd"
    tar -xzf "$work/zstd.tar.gz" -C "$work/zstd" --strip-components=1
    make -s -j "$jobs" -C "$work/zstd/programs" zstd-release CC=cc \
        HAVE_ZLIB=0 HAVE_LZMA=0 HAVE_LZ4=0 ZSTD_LEGACY_SUPPORT=0
    rm -f "${work:?}/zstd.tar.gz"
fi

llvm libcxx "$LIBCXX_SHA256" include src vendor LICENSE.TXT
llvm libcxxabi "$LIBCXXABI_SHA256" include src LICENSE.TXT
llvm compiler-rt "$COMPILER_RT_SHA256" lib/builtins LICENSE.TXT
llvm clang "$CLANG_SOURCE_SHA256" lib/Headers LICENSE.TXT

tree=$work/tree
rm -rf "${work:?}/tree"
mkdir -p "$tree/bin" "$tree/etc" "$tree/include/clang" "$tree/licenses"

# --- the headers ---

cp -R "$work/libcxx/include" "$tree/include/c++"
rm "$tree/include/c++/CMakeLists.txt" "$tree/include/c++/__config_site.in" \
    "$tree/include/c++/module.modulemap"
cp "$work"/libcxxabi/include/*.h "$tree/include/c++/"
cp "$root/c_src/cxx/config_site.h" "$tree/include/c++/__config_site"
cp "$work/libcxx/vendor/llvm/default_assertion_handler.in" "$tree/include/c++/__assertion_handler"

# The headers of clang for the two CPUs. Its source does not have the ones
# that its build makes for aarch64 (arm_neon.h). cosmocc has them, with no
# change.
for h in "$work"/clang/lib/Headers/*.h "$cosmocc"/include/third_party/aarch64/clang/*.h; do
    case ${h##*/} in
        altivec.h | amdgpu* | arm_cde.h | arm_cmse.h | arm_mve.h | armintr.h | arm64intr.h | builtins.h | \
            hexagon* | hlsl* | htm*.h | hvx* | lasx* | larch* | lsx* | msa.h | nvptx* | opencl* | ppc* | \
            riscv* | s390* | sifive* | vecintrin.h | velintrin* | wasm_* | __clang_cuda* | __clang_hip*) ;;
        *) [ -f "$tree/include/clang/${h##*/}" ] || cp "$h" "$tree/include/clang/" ;;
    esac
done
[ -f "$tree/include/clang/arm_neon.h" ] || { echo "$0: no arm_neon.h in $cosmocc" >&2; exit 1; }

for arch in x86_64 aarch64; do
    rm -rf "${work:?}/headers"
    sh "$root/scripts/musl_headers.sh" "$work" "$arch" "$work/headers"
    [ -d "$tree/include/generic" ] || mv "$work/headers/generic" "$tree/include/generic"
    mv "$work/headers/arch" "$tree/include/$arch"
done
cp -R "$root/c_src/tcc/compat" "$tree/include/compat"

# --- the options of clang, for each CPU ---
#
# <CFGDIR> is the folder of the file. A thread_local variable comes from
# __emutls_get_address() of libc++.a: the code is then the same on each
# system, and the linker and the loader have nothing to do for it.
for arch in x86_64 aarch64; do
    case $arch in
        x86_64) cpu="-fcf-protection=none" ;;
        # x18 belongs to macOS and Windows. An atomic operation is code, not
        # a call of a function of libgcc.
        aarch64) cpu="-ffixed-x18 -mno-outline-atomics -mbranch-protection=none" ;;
    esac
    cat > "$tree/etc/$arch-c.cfg" <<X
--target=$arch-linux-musl -fPIC -femulated-tls -fno-addrsig $cpu
-Wno-unused-command-line-argument
-nostdinc
-isystem <CFGDIR>/../include/clang
-isystem <CFGDIR>/../include/compat
-isystem <CFGDIR>/../include/$arch
-isystem <CFGDIR>/../include/generic
X
    # The headers of libc++ come first: its stddef.h reads the next one.
    awk '/^-isystem/ && !n++ { print "-isystem <CFGDIR>/../include/c++" } { print }' \
        "$tree/etc/$arch-c.cfg" > "$tree/etc/$arch-c++.cfg"
done

# --- libc++.a ---

# Each function has a section of its own, so a NIF gets only the ones that it
# uses. No name of the library leaves the NIF (c_src/cxx/config_site.h).
#
# The C library of beam.com runs the functions of __cxa_thread_atexit_impl()
# after the destructors of the pthread keys, and __emutls_get_address() has
# the thread_local variables in such a key. So libc++abi does not use that
# function: it has a key of its own, and patches/llvm/compiler-rt.patch keeps
# the variables for one more round of the destructors.
#
# The lines "FILE OBJECT FLAGS..." of the library for the CPU $1.
objects() {
    d=$work/obj-$1
    for f in algorithm any atomic barrier bind call_once charconv chrono condition_variable \
        condition_variable_destructor error_category exception expected filesystem/directory_entry \
        filesystem/directory_iterator filesystem/filesystem_clock filesystem/filesystem_error \
        filesystem/operations filesystem/path fstream functional future hash ios ios.instantiations \
        iostream legacy_pointer_safety locale memory memory_resource mutex mutex_destructor new_handler \
        new_helpers optional ostream print random random_shuffle regex ryu/d2fixed ryu/d2s ryu/f2s \
        shared_mutex stdexcept string strstream system_error thread typeinfo valarray variant vector \
        verbose_abort; do
        echo "$work/libcxx/src/$f.cpp $d/cxx_$(echo "$f" | tr / _).o -std=c++23 -I$work/libcxx/src" \
            "-D_LIBCPP_BUILDING_LIBRARY -D_LIBCPP_REMOVE_TRANSITIVE_INCLUDES -DLIBCXX_BUILDING_LIBCXXABI"
    done
    for f in abort_message cxa_aux_runtime cxa_default_handlers cxa_demangle cxa_exception \
        cxa_exception_storage cxa_guard cxa_handlers cxa_personality cxa_thread_atexit cxa_vector \
        cxa_virtual fallback_malloc private_typeinfo stdlib_exception stdlib_new_delete \
        stdlib_stdexcept stdlib_typeinfo; do
        echo "$work/libcxxabi/src/$f.cpp $d/abi_$f.o -std=c++23 -I$work/libcxx/src" \
            "-D_LIBCXXABI_BUILDING_LIBRARY -D_LIBCPP_BUILDING_LIBRARY -D_LIBCXXABI_DISABLE_VISIBILITY_ANNOTATIONS" \
            "-D__cxa_thread_atexit_impl=beam_com_none"
    done
    for f in "$work"/compiler-rt/lib/builtins/*.c "$work/compiler-rt/lib/builtins/cpu_model/$1.c" \
        "$work/compiler-rt/lib/builtins/cpu_model/x86.c"; do
        case $f in
            # Not for a NIF, or for another system.
            */apple_versioning.c | */os_version_check.c | */atomic_*.c | */crt*.c | */eprintf.c | \
                */enable_execute_stack.c | */trampoline_setup.c | */clear_cache.c) continue ;;
            */cpu_model/x86_64.c) continue ;;
            # The long double of 80 bits.
            */cpu_model/x86.c | *xf*.c | *xc3.c) [ "$1" = x86_64 ] || continue ;;
        esac
        echo "$f $d/rt_$(basename "$f" .c).o -std=c11 -fno-builtin" \
            "-I$work/compiler-rt/lib/builtins"
    done
}

cp "$clang" "$work/clang.com"
cat > "$work/cc.sh" <<X
set -eu
arch=\$1 src=\$2 o=\$3 lang=c++
shift 3
case \$src in *.c) lang=c ;; *) set -- -fvisibility-global-new-delete=force-hidden "\$@" ;; esac
exec sh "$work/clang.com" "--config=$tree/etc/\$arch-\$lang.cfg" -O2 -DNDEBUG -w \\
    -ffunction-sections -fdata-sections -fvisibility=hidden "-ffile-prefix-map=$work=." \\
    "\$@" -c "\$src" -o "\$o"
X
for arch in x86_64 aarch64; do
    rm -rf "${work:?}/obj-$arch"
    mkdir -p "$work/obj-$arch" "$tree/lib/$arch"
    objects "$arch" > "$work/list-$arch"
    sed "s/^/$arch /" "$work/list-$arch"
done > "$work/list"
xargs -P "$jobs" -L 1 sh "$work/cc.sh" < "$work/list"
for arch in x86_64 aarch64; do
    (cd "$work/obj-$arch" &&
        sh "$cosmocc/bin/$arch-linux-cosmo-ar" rcsD "$tree/lib/$arch/libc++.a" ./*.o)
done

# --- the files ---

cp "$work/clang/LICENSE.TXT" "$tree/licenses/llvm.txt"
cp "$root/licenses/musl.txt" "$root/licenses/cosmopolitan.txt" "$tree/licenses/"
for arch in x86_64 aarch64; do
    python3 "$root/scripts/ape_half.py" "$clang" "$arch" "$tree/bin/clang.com"
    chmod 755 "$tree/bin/clang.com"
    tar --sort=name --mtime=@0 --owner=0 --group=0 --numeric-owner --mode=u+w,go-w,a+rX --format=ustar \
        -C "$tree" -cf "$work/cxx-$arch.tar" bin etc include lib licenses
done
for arch in x86_64 aarch64; do
    "$work/zstd/programs/zstd" -q -f -19 --long=27 -T1 "$work/cxx-$arch.tar" -o "$out/cxx-$CXX_VERSION-$arch.tar.zst" &
done
wait
# The contents, to find a difference between two computers.
(cd "$tree" && for d in bin etc include/* lib/* licenses; do
    echo "# $(find "$d" -type f | LC_ALL=C sort | xargs sha256sum | sha256sum | cut -c1-16) $d"
done)
(cd "$work" && sha256sum cxx-x86_64.tar cxx-aarch64.tar | sed 's/^/# /')
(cd "$out" && for arch in x86_64 aarch64; do
    f=cxx-$CXX_VERSION-$arch.tar.zst
    cpu=$(echo "$arch" | tr a-z A-Z)
    echo "CXX_SIZE_$cpu=$(wc -c < "$f")"
    echo "CXX_SHA256_$cpu=$(sha256sum "$f" | cut -d' ' -f1)"
done)
