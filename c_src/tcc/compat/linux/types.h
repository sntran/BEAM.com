/* linux/types.h for code that reads a header of the kernel (circuits_i2c):
   musl has no headers of the kernel. */
#ifndef BEAM_COM_LINUX_TYPES_H
#define BEAM_COM_LINUX_TYPES_H
#include <stdint.h>
typedef int8_t __s8;
typedef uint8_t __u8;
typedef int16_t __s16;
typedef uint16_t __u16;
typedef int32_t __s32;
typedef uint32_t __u32;
typedef long long __s64;
typedef unsigned long long __u64;
typedef uint16_t __le16, __be16;
typedef uint32_t __le32, __be32;
typedef unsigned long long __le64, __be64;
#endif
