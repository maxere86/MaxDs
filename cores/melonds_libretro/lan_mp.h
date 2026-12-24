// Juego inalámbrico de DS por la red Wi-Fi, entre móviles y PC: ver lan_mp.cpp.
#pragma once

#include <cstdint>
#include <string>

namespace Lan {

constexpr int kMaxPlayers = 4;

// `network`: por qué red de Android (0 = la que toque; en Windows no se usa). Unirse no espera: ver joining().
bool create(int64_t network, const std::string& name, const std::string& game);
bool search(int64_t network);
bool join(int64_t network, std::string address, const std::string& name); // "ip" o "ip:puerto"
void leave();
bool ready();
bool joining();
std::string games();  // una línea por partida: dirección, nombre, juego, jugadores, máximo
std::string status(); // 0 nada, 1 uniéndose, 2 dentro, 3 rechazado, 4 perdida; después, los nombres (el propio con *)

// Para el núcleo, igual que en local_mp.h
int player();             // 0 si no está en una partida
void begin();
void end();
void new_frame();
int send_packet(uint8_t* data, int len, uint64_t timestamp);
int recv_packet(uint8_t* data, uint64_t* timestamp);
int send_cmd(uint8_t* data, int len, uint64_t timestamp);
int send_reply(uint8_t* data, int len, uint64_t timestamp, uint16_t aid);
int send_ack(uint8_t* data, int len, uint64_t timestamp);
int recv_host_packet(uint8_t* data, uint64_t* timestamp);
uint16_t recv_replies(uint8_t* data, uint64_t timestamp, uint16_t aidmask);

} // namespace Lan
