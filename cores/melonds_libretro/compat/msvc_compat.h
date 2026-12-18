/* Compatibilidad para compilar el núcleo de melonDS con Visual Studio (MSVC).
 * Se incluye automáticamente en todos sus archivos (/FI). melonDS solo admite
 * oficialmente GCC/Clang, que tienen estas extensiones de serie. */
#pragma once

#ifdef _MSC_VER
#include <intrin.h>

/* Atributos de GCC: MSVC no los entiende. Ojo: TinyVector usa __attribute__((packed));
 * sin él la estructura solo ocupa algo más de memoria, no cambia su comportamiento. */
#define __attribute__(x)
#define __attribute(x)

static __forceinline int __builtin_ctz(unsigned int x) {
    unsigned long i;
    _BitScanForward(&i, x);
    return (int)i;
}
static __forceinline int __builtin_ctzll(unsigned long long x) {
    unsigned long i;
    _BitScanForward64(&i, x);
    return (int)i;
}
static __forceinline int __builtin_clzll(unsigned long long x) {
    unsigned long i;
    _BitScanReverse64(&i, x);
    return 63 - (int)i;
}
#define __builtin_unreachable() __assume(0)
#define __builtin_expect(x, y) (x)

/* sha1.c necesita saber el orden de bytes; Windows en x86-64/ARM64 es little-endian. */
#ifndef __cplusplus
#ifndef LITTLE_ENDIAN
#define LITTLE_ENDIAN 1234
#define BIG_ENDIAN 4321
#define PDP_ENDIAN 3412
#endif
#ifndef BYTE_ORDER
#define BYTE_ORDER LITTLE_ENDIAN
#endif
#endif
#endif
