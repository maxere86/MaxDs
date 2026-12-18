// Giroscopio y acelerómetro para los núcleos (RETRO_ENVIRONMENT_GET_SENSOR_INTERFACE).
//
// - Mando con sensores (DualShock 4, DualSense, Switch Pro...): se usan sus sensores.
// - Ratón: mantener el clic derecho y arrastrar inclina la consola (como en Citra);
//   al soltar vuelve a estar recta.
// Los valores salen ya en los ejes de la 3DS: aceleración en g y giro en rad/s.
#pragma once

#include <SDL.h>
#include "libretro.h"

namespace Motion {

const retro_sensor_interface* iface();

// Una vez por fotograma, con el mando actual (o nullptr).
void update(SDL_GameController* pad);
bool pad_has_sensors();

// Ratón: clic derecho y arrastrar.
void begin_tilt(int x, int y);
void tilt(int x, int y);
void end_tilt();
bool tilting();

} // namespace Motion
