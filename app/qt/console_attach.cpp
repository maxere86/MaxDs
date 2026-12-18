// El programa es de ventana (no abre consola al hacer doble clic). Si se lanza desde una
// terminal, los mensajes se escriben en ella; si la salida está redirigida, ya va allí.
#ifdef _WIN32
#include <windows.h>
#include <cstdio>

void attach_parent_console() {
    HANDLE out = GetStdHandle(STD_OUTPUT_HANDLE);
    if (out && out != INVALID_HANDLE_VALUE && GetFileType(out) != FILE_TYPE_UNKNOWN) return; // redirigida
    if (!AttachConsole(ATTACH_PARENT_PROCESS)) return;
    FILE* f = nullptr;
    freopen_s(&f, "CONOUT$", "w", stdout);
    freopen_s(&f, "CONOUT$", "w", stderr);
}
#endif
