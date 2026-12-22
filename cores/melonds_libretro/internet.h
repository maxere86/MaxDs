// Internet de la DS (Nintendo WFC con servidores de fans).
#pragma once

#include <cstdint>

namespace Internet {

bool start();                                 // enciende el router virtual
void stop();
bool active();
int send(const uint8_t* frame, int length);   // trama Ethernet que envía la consola
int receive(uint8_t* frame);                  // siguiente trama para la consola (0 = ninguna)

} // namespace Internet
