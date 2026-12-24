cmake_minimum_required(VERSION 3.20)
# La versión de larpDs+: súbela antes de publicar (scripts/publicar.ps1 lo comprueba).
project(Emulador VERSION 1.5.0 LANGUAGES C CXX)
# Aplicación "larpDs+" en discord.com/developers (estado en Discord; vacío = desactivado). Es público.
set(MAXDS_DISCORD_ID "1583583324050296834" CACHE STRING "Application ID de Discord")
configure_file(cmake/maxds_version.h.in "${CMAKE_BINARY_DIR}/generated/maxds_version.h" @ONLY)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if (MSVC)
    add_compile_options(/utf-8 /W3)
    add_compile_definitions(_CRT_SECURE_NO_WARNINGS NOMINMAX)
    # Símbolos de depuración (.pdb) también en Release, para que los informes de cierre
    # inesperado digan función y línea.
    add_compile_options($<$<CONFIG:Release>:/Zi>)
    add_link_options($<$<CONFIG:Release>:/DEBUG> $<$<CONFIG:Release>:/OPT:REF> $<$<CONFIG:Release>:/OPT:ICF>)
endif()

# Todo lo compilado va a build/bin (y los núcleos a build/bin/cores),
# sin la subcarpeta Debug/Release que añade Visual Studio.
set(OUT_DIR "${CMAKE_BINARY_DIR}/bin")

# ---------------------------------------------------------------- SDL2
include(FetchContent)
set(SDL_SHARED OFF CACHE BOOL "" FORCE)
set(SDL_STATIC ON  CACHE BOOL "" FORCE)
set(SDL_TEST   OFF CACHE BOOL "" FORCE)
FetchContent_Declare(SDL2
    GIT_REPOSITORY https://github.com/libsdl-org/SDL.git
    GIT_TAG        release-2.30.9
    GIT_SHALLOW    TRUE
)
FetchContent_MakeAvailable(SDL2)

# Solo las cabeceras de Vulkan (la biblioteca vulkan-1.dll viene con el controlador de la tarjeta).
FetchContent_Declare(vulkan_headers
    GIT_REPOSITORY https://github.com/KhronosGroup/Vulkan-Headers.git
    GIT_TAG        v1.4.313
    GIT_SHALLOW    TRUE
)
FetchContent_MakeAvailable(vulkan_headers)

# ---------------------------------------------------------------- Programa principal (Qt)
# Qt 6: pasar -DCMAKE_PREFIX_PATH=C:/Qt/6.10.3/msvc2022_64 (o tener Qt en el PATH).
if (NOT CMAKE_PREFIX_PATH AND EXISTS "C:/Qt/6.10.3/msvc2022_64")
    list(APPEND CMAKE_PREFIX_PATH "C:/Qt/6.10.3/msvc2022_64")
endif()
find_package(Qt6 REQUIRED COMPONENTS Widgets OpenGL Network)

add_executable(emulador WIN32
    app/qt/main.cpp
    app/qt/main_window.cpp
    app/qt/main_window.h
    app/qt/render_window.cpp
    app/qt/render_window.h
    app/qt/app_config.cpp
    app/qt/app_config.h
    app/qt/config_dialog.cpp
    app/qt/config_dialog.h
    app/qt/library_page.cpp
    app/qt/rewind.cpp
    app/qt/cheats.cpp
    app/qt/game_properties.cpp
    app/qt/rooms_dialog.cpp
    app/qt/rooms_dialog.h
    app/qt/lan_dialog.cpp
    app/qt/lan_dialog.h
    app/qt/lobby_dialog.cpp
    app/qt/lobby_dialog.h
    app/qt/game_properties.h
    app/qt/main_window_extras.cpp
    app/qt/main_window_couch.cpp
    app/qt/main_window_media.cpp
    app/qt/main_window_update.cpp
    app/qt/main_window_covers.cpp
    app/qt/main_window_archive.cpp
    app/qt/archive.cpp
    app/qt/main_window_multi.cpp
    app/qt/discord.cpp
    app/recorder.cpp
    app/qt/library_page.h
    app/rom_info.cpp
    app/emu_session.cpp
    app/vulkan_bridge.cpp
    app/microphone.cpp
    app/i18n.cpp
    app/motion.cpp
    app/core_loader.cpp
    app/video.cpp
    app/audio.cpp
    app/input.cpp
    app/crash_handler.cpp
    app/library.cpp
)
set_target_properties(emulador PROPERTIES AUTOMOC ON OUTPUT_NAME larpDs)
if(WIN32)
    target_sources(emulador PRIVATE res/MaxDs.rc)
endif()
target_include_directories(emulador PRIVATE external/libretro app app/qt ${vulkan_headers_SOURCE_DIR}/include)
target_compile_definitions(emulador PRIVATE SDL_MAIN_HANDLED)
target_link_libraries(emulador PRIVATE Qt6::Widgets Qt6::OpenGL Qt6::Network SDL2::SDL2-static)
target_include_directories(emulador PRIVATE "${CMAKE_BINARY_DIR}/generated")
if (WIN32)
    target_link_libraries(emulador PRIVATE opengl32 dbghelp mfplat mfreadwrite mfuuid ole32)
    # Mensajes en la consola cuando se ejecuta desde una terminal (pruebas), sin abrir una
    # consola propia al hacer doble clic.
    target_sources(emulador PRIVATE app/qt/console_attach.cpp)
endif()
set_target_properties(emulador PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${OUT_DIR}$<0:>")

# Copiar junto al ejecutable las DLL de Qt que necesita (y las traducciones de sus diálogos).
if (WIN32)
    get_target_property(_qmake Qt6::qmake IMPORTED_LOCATION)
    get_filename_component(_qt_bin "${_qmake}" DIRECTORY)
    add_custom_command(TARGET emulador POST_BUILD
        COMMAND "${_qt_bin}/windeployqt.exe" --release --no-compiler-runtime --no-system-d3d-compiler
                --no-opengl-sw --no-translations
                --skip-plugin-types generic,networkinformation,iconengines
                "$<TARGET_FILE:emulador>"
        COMMAND "${CMAKE_COMMAND}" -E copy_directory "${CMAKE_CURRENT_SOURCE_DIR}/idiomas" "${OUT_DIR}/idiomas"
        COMMAND "${CMAKE_COMMAND}" -E make_directory "${OUT_DIR}/translations"
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${_qt_bin}/../translations/qtbase_es.qm" "${OUT_DIR}/translations/"
        COMMENT "Copiando las DLL de Qt y la traducción al español de sus diálogos")
endif()
# ---------------------------------------------------------------- Núcleo de DS: melonDS
option(BUILD_MELONDS "Compilar el núcleo de DS (melonDS)" ON)
if (BUILD_MELONDS)
    set(MELONDS_SOURCE_DIR "" CACHE PATH "Código fuente de melonDS (vacío = descargar la versión 1.1)")
    if (NOT MELONDS_SOURCE_DIR)
        FetchContent_Declare(melonds
            GIT_REPOSITORY https://github.com/melonDS-emu/melonDS.git
            GIT_TAG        1.1
            GIT_SHALLOW    TRUE
            SOURCE_SUBDIR  no-cmake # solo descargar: compilamos el núcleo nosotros
            # 3 arreglos mínimos para Visual Studio (arrays de tamaño variable, asm de GCC)
            PATCH_COMMAND  ${CMAKE_COMMAND} "-DPATCH=${CMAKE_CURRENT_SOURCE_DIR}/patches/melonds-msvc.patch"
                           -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/apply_patch.cmake"
            UPDATE_DISCONNECTED TRUE
        )
        FetchContent_MakeAvailable(melonds)
        set(MELONDS_SOURCE_DIR "${melonds_SOURCE_DIR}")
    endif()

    # Solo el núcleo (src/), sin la interfaz Qt, sin JIT (usa ensamblador de GNU) ni depurador GDB.
    # Con el renderizador OpenGL, para la resolución aumentada.
    include(cmake/melonds_gl_msvc.cmake)
    list(APPEND CMAKE_MODULE_PATH "${MELONDS_SOURCE_DIR}/cmake")
    set(ENABLE_JIT OFF)
    set(ENABLE_JIT_PROFILING OFF)
    set(ENABLE_OGLRENDERER ON)
    set(ENABLE_GDBSTUB OFF)
    set(DIRENT_INCLUDE_DIRS "${CMAKE_CURRENT_SOURCE_DIR}/cores/melonds_libretro/compat" CACHE PATH "" FORCE)
    add_subdirectory("${MELONDS_SOURCE_DIR}/src" melonds EXCLUDE_FROM_ALL)
    # melonDS usa inicializadores designados: con Visual Studio hace falta C++20.
    set_target_properties(core PROPERTIES CXX_STANDARD 20)
    target_sources(core PRIVATE "${MELONDS_SOURCE_DIR}/src/frontend/glad/glad.c")
    # El renderizador "compute" (OpenGL 4.3) no se usa y no compila con Visual Studio.
    set_source_files_properties("${MELONDS_SOURCE_DIR}/src/GPU3D_Compute.cpp" TARGET_DIRECTORY core
                                PROPERTIES HEADER_FILE_ONLY TRUE)
    target_compile_definitions(core PUBLIC "MELONDS_GL_HEADER=\"frontend/glad/glad.h\"")
    if (MSVC)
        target_compile_options(core PRIVATE
            "/FI${CMAKE_CURRENT_SOURCE_DIR}/cores/melonds_libretro/compat/msvc_compat.h"
            $<$<COMPILE_LANGUAGE:CXX>:/Zc:char8_t->  # u8string() devuelve std::string como en C++17
            /wd4244 /wd4267 /wd4305 /wd4996)         # avisos de conversiones: ruido en código ajeno
        target_compile_definitions(core PRIVATE _USE_MATH_DEFINES)  # M_PI
    endif()

    # Internet (Nintendo WFC): el router virtual que trae melonDS.
    add_subdirectory("${MELONDS_SOURCE_DIR}/src/net/libslirp" slirp EXCLUDE_FROM_ALL)
    if (MSVC)
        target_compile_options(slirp PRIVATE
            "/FI${CMAKE_CURRENT_SOURCE_DIR}/cores/melonds_libretro/compat/msvc_compat.h"
            /wd4244 /wd4267 /wd4996)
    endif()

    add_library(melonds_libretro SHARED
        cores/melonds_libretro/libretro.cpp
        cores/melonds_libretro/platform.cpp
        cores/melonds_libretro/local_mp.cpp
        cores/melonds_libretro/lan_mp.cpp
        cores/melonds_libretro/internet.cpp
    )
    target_include_directories(melonds_libretro PRIVATE external/libretro cores/melonds_libretro)
    target_link_libraries(melonds_libretro PRIVATE core slirp)
    if (WIN32)
        target_link_libraries(melonds_libretro PRIVATE ws2_32 iphlpapi)
    endif()
    if (MSVC)
        # Las cabeceras de melonDS necesitan la misma compatibilidad que su código.
        target_compile_options(melonds_libretro PRIVATE
            "/FI${CMAKE_CURRENT_SOURCE_DIR}/cores/melonds_libretro/compat/msvc_compat.h"
            /Zc:char8_t-)
        target_compile_definitions(melonds_libretro PRIVATE _SILENCE_CXX20_U8PATH_DEPRECATION_WARNING)
    endif()
    set_target_properties(melonds_libretro PROPERTIES
        PREFIX ""
        RUNTIME_OUTPUT_DIRECTORY "${OUT_DIR}/cores$<0:>"
        LIBRARY_OUTPUT_DIRECTORY "${OUT_DIR}/cores$<0:>"
    )
endif()

# ---------------------------------------------------------------- Núcleo de prueba
add_library(test_core SHARED cores/test_core/test_core.cpp)
target_include_directories(test_core PRIVATE external/libretro)
set_target_properties(test_core PROPERTIES
    PREFIX ""
    OUTPUT_NAME "test_core_libretro"
    RUNTIME_OUTPUT_DIRECTORY "${OUT_DIR}/cores$<0:>"
    LIBRARY_OUTPUT_DIRECTORY "${OUT_DIR}/cores$<0:>"
)
