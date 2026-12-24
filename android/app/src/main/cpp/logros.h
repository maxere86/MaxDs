// Logros de RetroAchievements con rcheevos. Todo pasa en el hilo de emulación.
// Solo en modo normal ("softcore"): se permiten trucos, estados guardados y rebobinar.
#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>

namespace Logros {

struct Host {
    std::function<uint32_t(uint32_t address, uint8_t* out, uint32_t count)> read_memory;
    // Petición a internet; la respuesta vuelve por response() con el mismo número.
    std::function<void(int id, const std::string& url, const std::string& post, const std::string& type)> request;
    // tipo: 0 = juego listo, 1 = logro conseguido, 2 = marcador, 3 = juego completado, 4 = aviso
    std::function<void(int type, const std::string& title, const std::string& text, const std::string& image)> notify;
};

std::string hash(const uint8_t* rom, size_t size); // "" si no se puede
void start(Host host, const std::string& game_hash, const std::string& user, const std::string& token, const std::string& server);
void stop();
void frame();
void idle();       // en pausa, de vez en cuando
void reset();      // al reiniciar la consola o cargar un estado
void response(int id, int status, std::string body);
std::string list(); // JSON

} // namespace Logros
