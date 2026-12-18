// Si el programa (o un núcleo) se cierra por un error, imprime dónde ocurrió:
// módulo, función, archivo y línea (requiere los .pdb junto a los ejecutables).
#include "crash_handler.h"

#ifdef _WIN32
#include <windows.h>
#include <dbghelp.h>
#include <cstdio>
#include <cstring>

namespace {

LONG WINAPI on_crash(EXCEPTION_POINTERS* ep) {
    HANDLE process = GetCurrentProcess();
    HANDLE thread = GetCurrentThread();
    SymSetOptions(SYMOPT_LOAD_LINES | SYMOPT_UNDNAME | SYMOPT_DEFERRED_LOADS);
    SymInitialize(process, nullptr, TRUE);

    std::fprintf(stderr, "\n*** Cierre inesperado: excepción 0x%08lX en 0x%p ***\n",
                 ep->ExceptionRecord->ExceptionCode, ep->ExceptionRecord->ExceptionAddress);

    CONTEXT ctx = *ep->ContextRecord;
    STACKFRAME64 frame{};
    frame.AddrPC.Offset = ctx.Rip;    frame.AddrPC.Mode = AddrModeFlat;
    frame.AddrFrame.Offset = ctx.Rbp; frame.AddrFrame.Mode = AddrModeFlat;
    frame.AddrStack.Offset = ctx.Rsp; frame.AddrStack.Mode = AddrModeFlat;

    for (int i = 0; i < 40; ++i) {
        if (!StackWalk64(IMAGE_FILE_MACHINE_AMD64, process, thread, &frame, &ctx, nullptr,
                         SymFunctionTableAccess64, SymGetModuleBase64, nullptr) ||
            frame.AddrPC.Offset == 0)
            break;
        DWORD64 addr = frame.AddrPC.Offset;

        char module_path[MAX_PATH] = "?";
        HMODULE module = nullptr;
        if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                                   GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                               reinterpret_cast<LPCSTR>(addr), &module))
            GetModuleFileNameA(module, module_path, MAX_PATH);
        const char* module_name = std::strrchr(module_path, '\\');
        module_name = module_name ? module_name + 1 : module_path;

        alignas(SYMBOL_INFO) char buf[sizeof(SYMBOL_INFO) + 256];
        auto* sym = reinterpret_cast<SYMBOL_INFO*>(buf);
        sym->SizeOfStruct = sizeof(SYMBOL_INFO);
        sym->MaxNameLen = 255;
        DWORD64 disp = 0;
        IMAGEHLP_LINE64 line{};
        line.SizeOfStruct = sizeof(line);
        DWORD line_disp = 0;

        if (SymFromAddr(process, addr, &disp, sym)) {
            if (SymGetLineFromAddr64(process, addr, &line_disp, &line))
                std::fprintf(stderr, "  #%02d %s!%s  (%s:%lu)\n", i, module_name, sym->Name,
                             line.FileName, line.LineNumber);
            else
                std::fprintf(stderr, "  #%02d %s!%s+0x%llx\n", i, module_name, sym->Name, disp);
        } else {
            std::fprintf(stderr, "  #%02d %s+0x%llx\n", i, module_name,
                         static_cast<unsigned long long>(addr - reinterpret_cast<DWORD64>(module)));
        }
    }
    std::fflush(stderr);
    return EXCEPTION_EXECUTE_HANDLER;
}

} // namespace

void install_crash_handler() { SetUnhandledExceptionFilter(on_crash); }

#else
void install_crash_handler() {}
#endif
