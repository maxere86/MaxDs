# Aplica un parche con git solo si no está ya aplicado.
# Uso: cmake -DPATCH=<archivo.patch> -P apply_patch.cmake   (desde la carpeta del código)
find_package(Git REQUIRED)
execute_process(COMMAND "${GIT_EXECUTABLE}" apply --ignore-whitespace --check -R "${PATCH}"
                RESULT_VARIABLE already OUTPUT_QUIET ERROR_QUIET)
if (already EQUAL 0)
    message(STATUS "Parche ya aplicado: ${PATCH}")
    return()
endif()
execute_process(COMMAND "${GIT_EXECUTABLE}" apply --ignore-whitespace "${PATCH}" RESULT_VARIABLE result)
if (NOT result EQUAL 0)
    message(FATAL_ERROR "No se pudo aplicar el parche ${PATCH}")
endif()
