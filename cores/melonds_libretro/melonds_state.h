// Estado compartido entre el adaptador libretro y las funciones Platform:: de melonDS.
#pragma once

#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "libretro.h"

namespace melonDS { class NDS; class Firmware; }

struct MelonState {
    std::unique_ptr<melonDS::NDS> nds;

    std::string system_dir;   // <system>/melonDS: BIOS, firmware...
    std::string save_dir;     // carpeta de partidas guardadas
    std::string rom_name;     // nombre del juego sin carpeta
    std::string save_path;    // <save_dir>/<juego>.sav

    // Partida guardada: melonDS avisa de cada escritura y la volcamos a disco con retraso,
    // para no reescribir el archivo cientos de veces seguidas.
    std::mutex save_lock;
    std::vector<uint8_t> save_data;
    bool save_dirty = false;
    uint64_t save_changed_ms = 0;

    // Ranura GBA: partida del cartucho de GBA (mismo sistema de guardado con retraso).
    std::string gba_save_path;
    std::vector<uint8_t> gba_save_data;
    bool gba_save_dirty = false;
    uint64_t gba_save_changed_ms = 0;

    // Micrófono que da el programa (interfaz libretro); mic == nullptr si no hay.
    retro_microphone_interface mic_iface{};
    retro_microphone_t* mic = nullptr;

    // Vibración que da el programa (cartucho de vibración de la ranura GBA); nullptr si no hay.
    retro_set_rumble_state_t rumble = nullptr;

    // Internet: aquí se guarda la identidad de la consola (MAC y ajustes de la Wi-Fi, con el
    // identificador que da Nintendo WFC). Vacío = sin internet.
    std::string wifi_path;
    bool wifi_own_firmware = false;

    bool stopped = false;     // melonDS pidió detenerse (p. ej. la consola se "apagó")

    retro_log_printf_t log = nullptr;
};

extern MelonState g_melon;

// Escribe la partida guardada si hay cambios pendientes (force = sin esperar).
void melon_flush_save(bool force);
// Guarda la identidad de la consola para internet (el juego la cambia al conectarse).
void melon_save_wifi(const melonDS::Firmware& firmware);
uint64_t melon_now_ms();
