/*
 * Standalone cross-platform dav1d configuration for freeimg (pure C, HAVE_ASM=0).
 * Supports MinGW/TDM-GCC, Linux/macOS/BSD GCC/Clang, and MSVC 2022 (Win32 & x64).
 */
#ifndef FREEIMG_DAV1D_CONFIG_H
#define FREEIMG_DAV1D_CONFIG_H

#define CONFIG_8BPC 1
#define CONFIG_16BPC 1
#define CONFIG_LOG 1
#define HAVE_ASM 0
#define CONFIG_ASM_DEBUG 0
#define TRIM_DSP_FUNCTIONS 0

/* Keep all dav1d symbols internal to freeimg (never export from DLL/.so) */
#ifndef DAV1D_API
#define DAV1D_API
#endif

#if defined(__BYTE_ORDER__) && defined(__ORDER_BIG_ENDIAN__) && (__BYTE_ORDER__ == __ORDER_BIG_ENDIAN__)
#define ENDIANNESS_BIG 1
#else
#define ENDIANNESS_BIG 0
#endif

#define ARCH_AARCH64 0
#define ARCH_ARM 0
#define ARCH_LOONGARCH 0
#define ARCH_LOONGARCH32 0
#define ARCH_LOONGARCH64 0
#define ARCH_PPC64LE 0
#define ARCH_RISCV 0
#define ARCH_RV32 0
#define ARCH_RV64 0
#define ARCH_X86 0
#define ARCH_X86_32 0
#define ARCH_X86_64 0

#define HAVE_AS_FUNC 0
#define HAVE_AS_ARCH_DIRECTIVE 0
#define HAVE_C11_GENERIC 0
#define HAVE_DLSYM 0
#define HAVE_ELF_AUX_INFO 0
#define HAVE_GETAUXVAL 0
#define HAVE_PTHREAD_GETAFFINITY_NP 0
#define HAVE_PTHREAD_SETAFFINITY_NP 0
#define HAVE_PTHREAD_SETNAME_NP 0
#define HAVE_PTHREAD_SET_NAME_NP 0
#define HAVE_PTHREAD_NP_H 0
#define HAVE_SIGACTION 0

#if defined(_WIN32) || defined(_WIN64)
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0601
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#define HAVE_CLOCK_GETTIME 0
#define HAVE_POSIX_MEMALIGN 0
#define HAVE_MEMALIGN 0
#define HAVE_ALIGNED_ALLOC 0
#define HAVE_UNISTD_H 0
#define HAVE_SYS_TYPES_H 1
#define HAVE_IO_H 1
/* Windows SDK defines WINAPI_FAMILY_PARTITION in <winapifamily.h>; MinGW fallback below */
#ifdef _MSC_VER
#include <winapifamily.h>
#endif
#ifndef WINAPI_FAMILY_PARTITION
#define WINAPI_FAMILY_PARTITION(x) 1
#endif
#ifndef WINAPI_PARTITION_DESKTOP
#define WINAPI_PARTITION_DESKTOP 1
#endif
#else
#define HAVE_CLOCK_GETTIME 1
#define HAVE_POSIX_MEMALIGN 0
#define HAVE_MEMALIGN 0
#define HAVE_ALIGNED_ALLOC 0
#define HAVE_UNISTD_H 1
#define HAVE_SYS_TYPES_H 1
#define HAVE_IO_H 0
#endif

#endif /* FREEIMG_DAV1D_CONFIG_H */
