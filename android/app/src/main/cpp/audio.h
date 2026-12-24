// Salida de sonido con AAudio. El hilo de emulación escribe; Android pide las muestras cuando las necesita.
#pragma once

#include <aaudio/AAudio.h>

#include <atomic>
#include <cstddef>
#include <cstdint>

class Audio {
public:
    ~Audio() { close(); }
    void open(double rate); // de las muestras que da el núcleo
    void close();
    void set_playing(bool playing);
    // Muestras estéreo. `keep_sync` ajusta el tono una pizca (inaudible) para que la cola ni se
    // vacíe ni crezca; con avance rápido se apaga y lo que no cabe se descarta.
    void write(const int16_t* data, size_t frames, bool keep_sync);
    void set_volume(float v) { volume_ = v; }

private:
    static constexpr size_t kSize = 16384;      // muestras estéreo; potencia de 2
    static constexpr size_t kTarget = 2400;     // 50 ms de margen

    static aaudio_data_callback_result_t on_data(AAudioStream*, void* self, void* out, int32_t frames);
    static void on_error(AAudioStream*, void* self, aaudio_result_t);

    AAudioStream* stream_ = nullptr;
    int16_t ring_[kSize * 2]{};
    std::atomic<size_t> written_{0}, read_{0};
    std::atomic<bool> lost_{false};             // se desconectó la salida (auriculares): hay que reabrir
    std::atomic<float> volume_{1.0f};
    double rate_ = 48000;
    bool playing_ = false;
    bool filling_ = true;                       // solo lo usa la función que pide muestras
    double pos_ = 0;                            // posición del remuestreo entre bloques
    int16_t last_[2]{};
};
