// Multijugador local de DS entre ventanas (procesos) de MaxDs+: ver local_mp.cpp.
#pragma once

#include <cstdint>

namespace LocalMP {

constexpr int kMaxPlayers = 4;

bool init(int player);   // 1..4; false si no se pudo (y entonces no hay conexión)
void shutdown();
int player();            // 0 si no está iniciado

void begin();
void end();
void new_frame();          // al empezar cada imagen (solo hace falta en Android: ver cerca.cpp)
int send_packet(uint8_t* data, int len, uint64_t timestamp);
int recv_packet(uint8_t* data, uint64_t* timestamp);
int send_cmd(uint8_t* data, int len, uint64_t timestamp);
int send_reply(uint8_t* data, int len, uint64_t timestamp, uint16_t aid);
int send_ack(uint8_t* data, int len, uint64_t timestamp);
int recv_host_packet(uint8_t* data, uint64_t* timestamp);
uint16_t recv_replies(uint8_t* data, uint64_t timestamp, uint16_t aidmask);

} // namespace LocalMP
