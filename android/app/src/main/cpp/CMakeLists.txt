# Parte nativa de larpDs+ para Android:
#   melonds_libretro  el mismo núcleo de DS que en Windows, aquí con el recompilador (JIT)
#   larpds            lo que lo ejecuta: imagen (OpenGL ES), sonido (AAudio) y botones
cmake_minimum_required(VERSION 3.22)
project(larpds_android C CXX)

get_filename_component(REPO "${CMAKE_CURRENT_SOURCE_DIR}/../../../../.." ABSOLUTE)
set(MELONDS_SOURCE_DIR "${REPO}/build/android/melonds" CACHE PATH "Código de melonDS 1.1 (lo descarga Gradle)")
set(NUCLEO "${REPO}/cores/melonds_libretro")

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
# Optimizado también al depurar: sin optimizar, la emulación no llega a su velocidad.
add_compile_options(-O2 -g)

# ---------------------------------------------------------------- melonDS
include(CheckSymbolExists)
include(CheckLibraryExists)
list(APPEND CMAKE_MODULE_PATH "${MELONDS_SOURCE_DIR}/cmake")
if (ANDROID_ABI STREQUAL "arm64-v8a")
    set(ARCHITECTURE ARM64)
elseif (ANDROID_ABI STREQUAL "x86_64")
    set(ARCHITECTURE x86_64)
else()
    message(FATAL_ERROR "melonDS solo tiene JIT para arm64-v8a y x86_64 (no ${ANDROID_ABI})")
endif()
add_compile_definitions(ARCHITECTURE_${ARCHITECTURE}=1)
set(ENABLE_JIT ON)
set(ENABLE_JIT_PROFILING OFF)
set(ENABLE_GDBSTUB OFF)
set(ENABLE_OGLRENDERER ON) # más resolución, con el parche ../../../../melonds-gles.patch (lo aplica Gradle)
add_subdirectory("${MELONDS_SOURCE_DIR}/src" melonds EXCLUDE_FROM_ALL)
get_target_property(fuentes core SOURCES) # el renderizador por compute shaders no se usa
list(REMOVE_ITEM fuentes GPU3D_Compute.cpp)
set_target_properties(core PROPERTIES SOURCES "${fuentes}")
target_compile_definitions(core PUBLIC "MELONDS_GL_HEADER=<GLES3/gl32.h>")
target_compile_options(core PRIVATE -w)
add_subdirectory("${MELONDS_SOURCE_DIR}/src/net/libslirp" slirp EXCLUDE_FROM_ALL)
target_compile_options(slirp PRIVATE -w)

add_library(melonds_libretro SHARED
    "${NUCLEO}/libretro.cpp"
    "${NUCLEO}/platform.cpp"
    "${NUCLEO}/internet.cpp"
    "${NUCLEO}/lan_mp.cpp"
    cerca.cpp) # en Windows es local_mp.cpp (que además conecta ventanas del mismo PC)
set_target_properties(melonds_libretro PROPERTIES CXX_STANDARD 17) # u8string() devuelve std::string
target_include_directories(melonds_libretro PRIVATE "${REPO}/external/libretro" "${NUCLEO}")
target_link_libraries(melonds_libretro PRIVATE core slirp log android GLESv3)
target_link_options(melonds_libretro PRIVATE -Wl,--exclude-libs,ALL)

# ---------------------------------------------------------------- Logros (RetroAchievements)
set(RCHEEVOS "${REPO}/build/android/rcheevos" CACHE PATH "Código de rcheevos 12.2 (lo descarga Gradle)")
file(GLOB RC_FUENTES "${RCHEEVOS}/src/*.c" "${RCHEEVOS}/src/rapi/*.c" "${RCHEEVOS}/src/rcheevos/*.c" "${RCHEEVOS}/src/rhash/*.c")
list(FILTER RC_FUENTES EXCLUDE REGEX "rc_libretro|rc_client_external|rc_client_raintegration")
add_library(rcheevos STATIC ${RC_FUENTES})
target_include_directories(rcheevos PUBLIC "${RCHEEVOS}/include" PRIVATE "${RCHEEVOS}/src")
target_compile_definitions(rcheevos PUBLIC RC_DISABLE_LUA)
target_compile_options(rcheevos PRIVATE -w)

# ---------------------------------------------------------------- Programa
add_library(larpds SHARED motor.cpp archivos.cpp audio.cpp pantalla.cpp filtros.cpp logros.cpp)
target_include_directories(larpds PRIVATE "${REPO}/external/libretro")
target_compile_options(larpds PRIVATE -Wall)
target_link_libraries(larpds PRIVATE rcheevos android log EGL GLESv3 aaudio z dl)
