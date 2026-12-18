// ==== MaxDs+: funciones extra de Azahar ====
// build_azahar.ps1 añade este archivo al final de src/citra_libretro/citra_libretro.cpp.
// MaxDs+ las busca con GetProcAddress; si no están (otro Azahar), esas opciones no aparecen.
#include "core/hle/kernel/kernel.h"
#include "core/hle/service/am/am.h"
#include "core/hle/service/nfc/nfc.h"
#include "core/hle/service/sm/sm.h"

#if defined(_WIN32)
#define MAXDS_EXPORT extern "C" __declspec(dllexport)
#else
#define MAXDS_EXPORT extern "C" __attribute__((visibility("default")))
#endif

// Instala un .cia (actualización, DLC o juego) en la NAND/SD emulada. Necesita un juego abierto
// (las carpetas del usuario se preparan al cargarlo). Devuelve Service::AM::InstallStatus:
// 0 bien, 1 no se pudo abrir, 2 no existe, 3 cancelado, 4 no válido, 5 cifrado.
MAXDS_EXPORT int maxds_install_cia(const char* path) {
    if (!path)
        return int(Service::AM::InstallStatus::ErrorInvalid);
    return int(Service::AM::InstallCIA(std::string(path)));
}

static std::shared_ptr<Service::NFC::Module::Interface> maxds_nfc() {
    auto& system = Core::System::GetInstance();
    if (!system.IsPoweredOn())
        return nullptr;
    return system.ServiceManager().GetService<Service::NFC::Module::Interface>("nfc:u");
}

// Pone un amiibo (archivo .bin/.amiibo de 540 bytes) sobre el lector. true si se pudo.
MAXDS_EXPORT bool maxds_load_amiibo(const char* path) {
    auto nfc = maxds_nfc();
    if (!nfc || !path)
        return false;
    std::scoped_lock lock{Core::System::GetInstance().Kernel().GetHLELock()};
    return nfc->LoadAmiibo(std::string(path));
}

MAXDS_EXPORT void maxds_remove_amiibo() {
    auto nfc = maxds_nfc();
    if (!nfc)
        return;
    std::scoped_lock lock{Core::System::GetInstance().Kernel().GetHLELock()};
    nfc->RemoveAmiibo();
}
