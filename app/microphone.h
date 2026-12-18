// Micrófono para los núcleos (interfaz libretro RETRO_ENVIRONMENT_GET_MICROPHONE_INTERFACE).
// Captura del micrófono del PC con SDL, solo mientras el juego lo tiene activado, y una
// "tecla de soplido" que manda ruido fuerte (para soplar en Nintendogs, Zelda, etc.).
#pragma once

#include <atomic>
#include "libretro.h"

namespace Microphone {

enum Mode { ModePc = 0, ModeKeyOnly = 1, ModeOff = 2 };

void set_mode(Mode mode);        // ModePc usa el micro del PC; con las otras no se abre nunca
Mode mode();
void set_blowing(bool blowing);  // mantener la tecla de soplido
bool take_failure();             // true una vez cada vez que el micro del PC no se pudo abrir

// Interfaz que se entrega a los núcleos.
const retro_microphone_interface* iface();

} // namespace Microphone
