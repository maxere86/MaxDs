// Filtros de imagen, en el orden en que los numera Kotlin (Filtro).
#pragma once
constexpr int kFilterCount = 8;
extern const char* const kFilters[kFilterCount]; // cada uno define: vec3 filtro(vec2 p)
