// Rebobinar: guarda estados del juego cada pocos fotogramas, comprimidos en otro hilo para
// no frenar la emulación, hasta un límite de memoria. Al rebobinar se sacan del más nuevo
// al más viejo.
#pragma once

#include <QByteArray>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>
#include <vector>

class Rewind {
public:
    Rewind();
    ~Rewind();

    void clear();
    void set_budget(size_t bytes) { budget_ = bytes; }

    // Entrega un estado recién guardado (se comprime en segundo plano).
    void push(std::vector<unsigned char>&& state);
    // Un vector ya usado (para no reservar memoria nueva en cada instantánea).
    std::vector<unsigned char> recycled();
    // Saca el estado más reciente, ya descomprimido. false si no queda ninguno.
    bool pop(std::vector<unsigned char>& state);

    size_t count() const;
    size_t memory() const;

private:
    void worker();

    mutable std::mutex mutex_;
    std::condition_variable wake_;
    std::thread thread_;
    bool quit_ = false;
    std::vector<unsigned char> pending_;    // último estado sin comprimir todavía
    std::vector<unsigned char> spare_;      // vector libre para la próxima instantánea
    bool has_pending_ = false;
    std::deque<QByteArray> states_;         // comprimidos, del más viejo al más nuevo
    size_t used_ = 0;
    size_t budget_ = 300u * 1024 * 1024;
    unsigned generation_ = 0;               // cambia con clear() para descartar trabajo viejo
};
