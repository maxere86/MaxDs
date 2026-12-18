// Salida de audio: el núcleo entrega muestras estéreo de 16 bits y las encolamos en SDL.
#pragma once

#include <SDL.h>
#include <cstddef>
#include <cstdint>
#include <vector>

class Audio {
public:
    // Abre el dispositivo a la frecuencia del núcleo. Si no hay audio, sigue sin sonido.
    bool init(double sample_rate);
    void shutdown();

    // Descartar el sonido pendiente (al cargar un estado guardado).
    void clear() { if (device_) SDL_ClearQueuedAudio(device_); }

    // frames = pares (izquierda, derecha)
    void push(const int16_t* data, size_t frames);

    // Volumen de 0 a 100 y silencio.
    void set_volume(int percent, bool muted) { volume_ = percent < 0 ? 0 : percent > 100 ? 100 : percent; muted_ = muted; }

private:
    SDL_AudioDeviceID device_ = 0;
    int rate_ = 0;
    int volume_ = 100;
    bool muted_ = false;
    std::vector<int16_t> scaled_;
};
