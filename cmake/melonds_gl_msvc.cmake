# Arreglo para compilar el renderizador OpenGL de melonDS con Visual Studio.
# El shader xBRZ (que melonDS no usa) es una cadena de más de 16 KB, el máximo de MSVC:
# se deja vacía. Se puede ejecutar varias veces sin problema.
set(_file "${MELONDS_SOURCE_DIR}/src/GPU_OpenGL_shaders.h")
file(READ "${_file}" _text)
set(_start_marker "const char* kCompositorFS_xBRZ = R\"(")
string(FIND "${_text}" "${_start_marker}" _start)
if (_start GREATER -1)
    string(SUBSTRING "${_text}" ${_start} -1 _rest)
    string(FIND "${_rest}" ")\";" _len)
    math(EXPR _end "${_start} + ${_len} + 3")
    string(SUBSTRING "${_text}" 0 ${_start} _before)
    string(SUBSTRING "${_text}" ${_end} -1 _after)
    file(WRITE "${_file}" "${_before}const char* kCompositorFS_xBRZ = \"\"; // vaciado por MaxDs (MSVC)${_after}")
    message(STATUS "melonDS: shader xBRZ vaciado para MSVC")
endif()
