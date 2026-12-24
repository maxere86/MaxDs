// Cada filtro recibe la posición en píxeles de la DS y usa:
//   T(p)      color en p, mezclando con los vecinos si cae entre dos
//   N(p)      color del píxel de la DS que contiene p
//   uScale    píxeles de la pantalla por píxel de la imagen (que puede venir ya ampliada)
//   uRes      píxeles de la imagen por píxel de la DS
// Los de varios autores vienen de melonDS Android (GPLv3), pasados a OpenGL ES 3.
#include "filtros.h"

namespace {

// Píxeles nítidos y del mismo tamaño aunque la escala no sea entera: solo se mezclan los bordes.
const char* kSharp = R"(
vec3 filtro(vec2 p) {
    float s = max(uScale, 1.0);
    p *= uRes;
    vec2 cell = floor(p), d = fract(p) - 0.5;
    float flat_part = 0.5 - 0.5 / s;
    return T((cell + (d - clamp(d, -flat_part, flat_part)) * s + 0.5) / uRes);
}
)";

const char* kSmooth = "vec3 filtro(vec2 p) { return T(p); }\n";

// 2xBR. Copyright (C) 2011 Hyllian/Jararaca - sergiogdb@gmail.com (GPL v2 o posterior)
const char* kXbr = R"(
float reduce(vec3 c) { return dot(c, vec3(65536.0, 255.0, 1.0)); }
vec3 filtro(vec2 p) {
    vec2 fp = step(0.5, fract(p));
    vec2 up = vec2(0.0, -1.0), left = vec2(-1.0, 0.0);
    vec2 g1 = up * (fp.x + fp.y - 1.0) + left * (fp.x - fp.y);
    vec2 g2 = up * (fp.y - fp.x) + left * (fp.x + fp.y - 1.0);
    vec3 E = N(p), F = N(p - g2);
    float b = reduce(N(p + g1)), c = reduce(N(p + g1 - g2)), d = reduce(N(p + g2)), e = reduce(E), f = reduce(F);
    float g = reduce(N(p - g1 + g2)), h = reduce(N(p - g1)), i = reduce(N(p - g1 - g2));
    if (h == f && h != e && ((e == g && (h == i || e == d)) || (e == c && (h == i || e == b)))) return mix(E, F, 0.5);
    return E;
}
)";

const char* kHq2x = R"(
const float mx = 0.325, k = -0.250, max_w = 0.25, min_w = -0.05, lum_add = 0.25;
float D(vec3 a, vec3 b) { return dot(abs(a - b), vec3(1.0)); }
float S(vec3 a) { return dot(a, vec3(1.0)); }
vec3 filtro(vec2 p) {
    const float h = 0.5;
    vec3 c00 = N(p + vec2(-h, -h)), c10 = N(p + vec2(0.0, -h)), c20 = N(p + vec2(h, -h));
    vec3 c01 = N(p + vec2(-h, 0.0)), c11 = N(p), c21 = N(p + vec2(h, 0.0));
    vec3 c02 = N(p + vec2(-h, h)), c12 = N(p + vec2(0.0, h)), c22 = N(p + vec2(h, h));
    float md1 = D(c00, c22), md2 = D(c02, c20);
    float w1 = D(c22, c11) * md2, w2 = D(c02, c11) * md1, w3 = D(c00, c11) * md2, w4 = D(c20, c11) * md1;
    float t1 = w1 + w3, t2 = w2 + w4, ww = max(t1, t2) + 0.001;
    c11 = (w1 * c00 + w2 * c20 + w3 * c22 + w4 * c02 + ww * c11) / (t1 + t2 + ww);
    float lc1 = k / (0.12 * S(c10 + c12 + c11) + lum_add), lc2 = k / (0.12 * S(c01 + c21 + c11) + lum_add);
    w1 = clamp(lc1 * D(c11, c10) + mx, min_w, max_w);
    w2 = clamp(lc2 * D(c11, c21) + mx, min_w, max_w);
    w3 = clamp(lc1 * D(c11, c12) + mx, min_w, max_w);
    w4 = clamp(lc2 * D(c11, c01) + mx, min_w, max_w);
    return w1 * c10 + w2 * c21 + w3 * c12 + w4 * c01 + (1.0 - w1 - w2 - w3 - w4) * c11;
}
)";

// 4xGLSLHqFilter. Copyright (C) 2005 guest(r) - guest.r@gmail.com (GPL v2 o posterior)
const char* kHq4x = R"(
const float mx = 1.00, k = -1.10, max_w = 0.75, min_w = 0.03, lum_add = 0.33;
float D(vec3 a, vec3 b) { return dot(abs(a - b), vec3(1.0)); }
float S(vec3 a) { return dot(a, vec3(1.0)); }
vec3 filtro(vec2 p) {
    const float q = 0.25, h = 0.5;
    vec3 c = N(p);
    vec3 i1 = N(p + vec2(-q, -q)), i2 = N(p + vec2(q, -q)), i3 = N(p + vec2(q, q)), i4 = N(p + vec2(-q, q));
    vec3 o1 = N(p + vec2(-h, -h)), o2 = N(p + vec2(h, -h)), o3 = N(p + vec2(h, h)), o4 = N(p + vec2(-h, h));
    vec3 s1 = N(p + vec2(0.0, -h)), s2 = N(p + vec2(h, 0.0)), s3 = N(p + vec2(0.0, h)), s4 = N(p + vec2(-h, 0.0));
    float ko1 = D(o1, c), ko2 = D(o2, c), ko3 = D(o3, c), ko4 = D(o4, c);
    float k1 = min(D(i1, i3), max(ko1, ko3)), k2 = min(D(i2, i4), max(ko2, ko4));
    float w1 = k2, w2 = k1, w3 = k2, w4 = k1;
    if (ko3 < ko1) w1 *= ko3 / ko1;
    if (ko4 < ko2) w2 *= ko4 / ko2;
    if (ko1 < ko3) w3 *= ko1 / ko3;
    if (ko2 < ko4) w4 *= ko2 / ko4;
    c = (w1 * o1 + w2 * o2 + w3 * o3 + w4 * o4 + 0.001 * c) / (w1 + w2 + w3 + w4 + 0.001);
    w1 = k * S(abs(i1 - c) + abs(i3 - c)) / (0.125 * S(i1 + i3) + lum_add);
    w2 = k * S(abs(i2 - c) + abs(i4 - c)) / (0.125 * S(i2 + i4) + lum_add);
    w3 = k * S(abs(s1 - c) + abs(s3 - c)) / (0.125 * S(s1 + s3) + lum_add);
    w4 = k * S(abs(s2 - c) + abs(s4 - c)) / (0.125 * S(s2 + s4) + lum_add);
    w1 = clamp(w1 + mx, min_w, max_w);
    w2 = clamp(w2 + mx, min_w, max_w);
    w3 = clamp(w3 + mx, min_w, max_w);
    w4 = clamp(w4 + mx, min_w, max_w);
    return (w1 * (i1 + i3) + w2 * (i2 + i4) + w3 * (s1 + s3) + w4 * (s2 + s4) + c) / (2.0 * (w1 + w2 + w3 + w4) + 1.0);
}
)";

// "Improved texture interpolation", de Iñigo Quílez.
const char* kQuilez = R"(
vec3 filtro(vec2 p) {
    p = p * uRes + 0.5;
    vec2 i = floor(p), f = p - i;
    f = f * f * f * (f * (f * 6.0 - 15.0) + 10.0);
    return T((i + f - 0.5) / uRes);
}
)";

// Rejilla de una pantalla LCD. Autor: Gigaherz (dominio público)
const char* kLcd = R"(
vec3 filtro(vec2 p) {
    const float pi = 3.141592654;
    vec2 angle = p * 2.0 * pi;
    float y = (16.0 + sin(angle.y)) / 17.0;
    vec3 x = (4.0 + sin(angle.x + pi * vec3(0.5, 0.5 - 2.0 / 3.0, 0.5 - 4.0 / 3.0))) / 5.0;
    return y * x * (uRes > 1.5 ? T(p) : N(p));
}
)";

// Líneas de televisor. Autor: Themaister (dominio público)
const char* kScanlines = R"(
vec3 filtro(vec2 p) {
    vec2 wave = vec2(0.05, 0.15) * sin(p * vec2(3.1415, 2.0 * 3.1415));
    return clamp((uRes > 1.5 ? T(p) : N(p)) * (0.95 + wave.x + wave.y), 0.0, 1.0);
}
)";

} // namespace

const char* const kFilters[kFilterCount] = {kSharp, kSmooth, kXbr, kHq2x, kHq4x, kQuilez, kLcd, kScanlines};
