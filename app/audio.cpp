#include "audio.h"

#include <cmath>
#include <cstdio>

bool Audio::init(double sample_rate) {
    shutdown();
    if (SDL_WasInit(SDL_INIT_AUDIO) == 0 && SDL_InitSubSystem(SDL_INIT_AUDIO) != 0) {
        std::fprintf(stderr, "Audio no disponible: %s\n", SDL_GetError());
        return false;
    }

    SDL_AudioSpec want{}, have{};
    want.freq = static_cast<int>(std::lround(sample_rate > 0 ? sample_rate : 44100.0));
    want.format = AUDIO_S16SYS;
    want.channels = 2;
    want.samples = 1024;
    want.callback = nullptr; // usamos SDL_QueueAudio

    device_ = SDL_OpenAudioDevice(nullptr, 0, &want, &have, 0);
    if (!device_) {
        std::fprintf(stderr, "No se pudo abrir el audio: %s\n", SDL_GetError());
        return false;
    }
    rate_ = have.freq;
    SDL_PauseAudioDevice(device_, 0);
    std::printf("Audio: %d Hz, estéreo\n", rate_);
    return true;
}

void Audio::shutdown() {
    if (device_) {
        SDL_CloseAudioDevice(device_);
        device_ = 0;
    }
}

void Audio::push(const int16_t* data, size_t frames) {
    if (!device_ || !data || frames == 0) return;
    // Si se acumula más de ~0,2 s (el emulador va más rápido que el audio), descartamos
    // para que el retraso no crezca.
    const Uint32 max_bytes = static_cast<Uint32>(rate_ / 5) * 4;
    if (SDL_GetQueuedAudioSize(device_) > max_bytes) return;
    if (muted_ || volume_ == 0) return;
    if (volume_ < 100) {
        scaled_.resize(frames * 2);
        for (size_t i = 0; i < frames * 2; ++i) scaled_[i] = static_cast<int16_t>(data[i] * volume_ / 100);
        data = scaled_.data();
    }
    SDL_QueueAudio(device_, data, static_cast<Uint32>(frames * 2 * sizeof(int16_t)));
}
