// __config_site of libc++ (scripts/cxx.sh): the values that the CMake files
// of libc++ write for a system with musl and pthreads.
#ifndef _LIBCPP___CONFIG_SITE
#define _LIBCPP___CONFIG_SITE

#define _LIBCPP_ABI_VERSION 1
#define _LIBCPP_ABI_NAMESPACE __1
#define _LIBCPP_HAS_MUSL_LIBC
#define _LIBCPP_HAS_THREAD_API_PTHREAD
#define _LIBCPP_HAS_NO_VENDOR_AVAILABILITY_ANNOTATIONS
// libc++.a is a part of each NIF, and its names stay in the NIF (the option
// LIBCXX_HERMETIC_STATIC_LIBRARY of libc++).
#define _LIBCPP_DISABLE_VISIBILITY_ANNOTATIONS
// The modules of C++20 and the database of the time zones need files that
// the download does not have.
#define _LIBCPP_HAS_NO_STD_MODULES
#define _LIBCPP_HAS_NO_TIME_ZONE_DATABASE
#define _LIBCPP_PSTL_BACKEND_STD_THREAD
// _LIBCPP_HARDENING_MODE_NONE, the default of libc++.
#define _LIBCPP_HARDENING_MODE_DEFAULT 2

#endif
