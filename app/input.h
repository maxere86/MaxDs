// Entrada: teclado y ratón (los entrega la interfaz) y mando (SDL), traducidos a libretro.
//
// Cada control de la consola (Control) tiene una tecla y una entrada del mando, configurables.
// Las entradas del mando se guardan como "códigos": un botón SDL (0..) o un eje con dirección
// (PadCode::axis). Así un gatillo, un stick o un botón se tratan igual.
// Ratón: clic izquierdo = tocar la pantalla táctil.
#pragma once

#include <SDL.h>
#include <array>
#include <cstdint>
#include <vector>
#include "video.h"

enum Control : int {
    CtlUp, CtlDown, CtlLeft, CtlRight,
    CtlA, CtlB, CtlX, CtlY,
    CtlL, CtlR, CtlZL, CtlZR,
    CtlStart, CtlSelect,
    CtlStickUp, CtlStickDown, CtlStickLeft, CtlStickRight,
    CtlCUp, CtlCDown, CtlCLeft, CtlCRight, // C-Stick (New 3DS) y cursor de la pantalla táctil
    CtlTouch,                              // tocar la pantalla táctil donde está el cursor
    CtlCount
};

namespace PadCode {
constexpr int kNone = -1;
constexpr int kAxisBase = 100;
inline int button(SDL_GameControllerButton b) { return int(b); }
inline int axis(SDL_GameControllerAxis a, bool negative) { return kAxisBase + int(a) * 2 + (negative ? 1 : 0); }
inline bool is_axis(int code) { return code >= kAxisBase; }
} // namespace PadCode

using PadMap = std::array<int, CtlCount>;
PadMap default_pad_map();

class Input {
public:
    void init();
    void shutdown();

    // Teclado: control pulsado o soltado.
    void set_control(int control, bool down);
    void release_all();   // al perder el foco, para que no se quede nada pulsado

    // Ratón en píxeles reales de la ventana de juego.
    void set_pointer(int x, int y, bool down);

    // Mando
    void set_pad_map(const PadMap& map) { pad_map_ = map; }
    // Zona muerta de cada stick, en % (se suma a la que ya aplique el núcleo).
    void set_dead_zones(int left, int right) { dead_left_ = left; dead_right_ = right; }
    // El stick izquierdo también vale de cruceta (consolas sin stick: DS).
    void set_stick_as_dpad(bool on) { stick_dpad_ = on; }
    // Códigos que el juego no debe ver (botones usados en un atajo que se está pulsando).
    void set_suppressed(std::vector<int> codes) { suppressed_ = std::move(codes); }
    // Botones del mando recién pulsados (para moverse por la biblioteca).
    struct PadPresses { bool up = false, down = false, left = false, right = false, accept = false, prev_tab = false, next_tab = false,
                        back = false, favorite = false, menu = false; };
    // Lee el mando (llamar una vez por fotograma).
    PadPresses poll_pad();
    // Fuerza de una entrada del mando, de 0 a 32767.
    int magnitude(int code) const;
    bool active(int code) const { return magnitude(code) >= kActiveThreshold; }
    // Entradas del mando pulsadas ahora (para asignarlas en la configuración).
    std::vector<int> active_codes() const;
    bool has_pad() const { return pad_ != nullptr; }
    void set_test_right_stick(int x, int y) { test_rx_ = x; test_ry_ = y; } // pruebas sin mando
    const char* pad_name() const;

    int16_t state(unsigned port, unsigned device, unsigned index, unsigned id,
                  const ViewRect& viewport) const;

    static constexpr int kActiveThreshold = 20000;

private:
    bool control_down(int control) const;
    bool joypad(unsigned id) const;
    bool stick_dpad(unsigned id) const;
    int16_t analog(unsigned index, unsigned id) const;
    int16_t pointer(unsigned id, const ViewRect& viewport) const;
    int game_magnitude(int code) const; // igual que magnitude, sin los códigos suprimidos

    SDL_GameController* pad_ = nullptr;
    PadMap pad_map_ = default_pad_map();
    int dead_left_ = 0, dead_right_ = 0;
    bool stick_dpad_ = false;
    std::vector<int> suppressed_;
    bool keys_[CtlCount] = {};
    bool nav_prev_[10] = {};
    int mouse_x_ = 0, mouse_y_ = 0;
    bool mouse_down_ = false;
    int test_rx_ = 0, test_ry_ = 0;
};
