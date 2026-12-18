#include "microphone.h"

#include <SDL.h>

#include <algorithm>
#include <cstdio>
#include <deque>
#include <mutex>
#include <random>

namespace Microphone {
namespace {

std::atomic<int> g_mode{ModePc};
std::atomic<bool> g_blowing{false};
std::atomic<bool> g_failed{false};

// Un "micrófono" abierto por un núcleo.
struct Mic {
    unsigned rate = 48000;
    bool active = false;                 // el juego está escuchando
    SDL_AudioDeviceID device = 0;        // solo abierto mientras active && ModePc
    std::mutex lock;
    std::deque<int16_t> buffer;          // lo capturado y aún no leído
    std::minstd_rand rng{12345};
};

void SDLCALL capture_cb(void* user, Uint8* stream, int len) {
    Mic* m = static_cast<Mic*>(user);
    const int16_t* s = reinterpret_cast<const int16_t*>(stream);
    size_t n = size_t(len) / 2;
    std::lock_guard<std::mutex> g(m->lock);
    m->buffer.insert(m->buffer.end(), s, s + n);
    const size_t max = m->rate / 2; // medio segundo como mucho: el resto es retraso
    if (m->buffer.size() > max) m->buffer.erase(m->buffer.begin(), m->buffer.begin() + (m->buffer.size() - max));
}

void close_device(Mic* m) {
    if (m->device) {
        SDL_CloseAudioDevice(m->device);
        m->device = 0;
    }
    std::lock_guard<std::mutex> g(m->lock);
    m->buffer.clear();
}

void open_device(Mic* m) {
    if (m->device || g_mode.load() != ModePc) return;
    if (SDL_WasInit(SDL_INIT_AUDIO) == 0 && SDL_InitSubSystem(SDL_INIT_AUDIO) != 0) { g_failed = true; return; }
    SDL_AudioSpec want{}, have{};
    want.freq = int(m->rate);
    want.format = AUDIO_S16SYS;
    want.channels = 1;
    want.samples = 512;
    want.callback = capture_cb;
    want.userdata = m;
    m->device = SDL_OpenAudioDevice(nullptr, 1, &want, &have, 0); // SDL convierte al formato pedido
    if (!m->device) {
        std::fprintf(stderr, "Micrófono: no se pudo abrir (%s)\n", SDL_GetError());
        g_failed = true;
        return;
    }
    SDL_PauseAudioDevice(m->device, 0);
    std::printf("Micrófono: abierto a %u Hz\n", m->rate);
}

void apply(Mic* m) {
    if (m->active && g_mode.load() == ModePc) open_device(m);
    else close_device(m);
}

Mic* g_open = nullptr; // los núcleos abren uno; se guarda para aplicar cambios de modo

retro_microphone_t* RETRO_CALLCONV open_mic(const retro_microphone_params_t* params) {
    Mic* m = new Mic;
    if (params && params->rate) m->rate = params->rate;
    g_open = m;
    return reinterpret_cast<retro_microphone_t*>(m);
}

void RETRO_CALLCONV close_mic(retro_microphone_t* mic) {
    Mic* m = reinterpret_cast<Mic*>(mic);
    if (!m) return;
    close_device(m);
    if (g_open == m) g_open = nullptr;
    delete m;
}

bool RETRO_CALLCONV get_params(const retro_microphone_t* mic, retro_microphone_params_t* params) {
    const Mic* m = reinterpret_cast<const Mic*>(mic);
    if (!m || !params) return false;
    params->rate = m->rate;
    return true;
}

bool RETRO_CALLCONV set_mic_state(retro_microphone_t* mic, bool state) {
    Mic* m = reinterpret_cast<Mic*>(mic);
    if (!m) return false;
    if (m->active != state) std::printf("Micrófono: el juego %s\n", state ? "escucha" : "deja de escuchar");
    m->active = state;
    apply(m);
    return true;
}

bool RETRO_CALLCONV get_mic_state(const retro_microphone_t* mic) {
    const Mic* m = reinterpret_cast<const Mic*>(mic);
    return m && m->active;
}

// Nunca bloquea: devuelve lo que haya (el soplido rellena siempre todo lo pedido).
int RETRO_CALLCONV read_mic(retro_microphone_t* mic, int16_t* samples, size_t num) {
    Mic* m = reinterpret_cast<Mic*>(mic);
    if (!m || !samples || !m->active) return -1;
    if (g_blowing.load() && g_mode.load() != ModeOff) {
        std::uniform_int_distribution<int> d(-28000, 28000);
        for (size_t i = 0; i < num; ++i) samples[i] = int16_t(d(m->rng));
        std::lock_guard<std::mutex> g(m->lock);
        m->buffer.clear();
        return int(num);
    }
    std::lock_guard<std::mutex> g(m->lock);
    size_t n = std::min(num, m->buffer.size());
    std::copy(m->buffer.begin(), m->buffer.begin() + n, samples);
    m->buffer.erase(m->buffer.begin(), m->buffer.begin() + n);
    return int(n);
}

const retro_microphone_interface kIface = {
    RETRO_MICROPHONE_INTERFACE_VERSION, open_mic, close_mic, get_params, set_mic_state, get_mic_state, read_mic,
};

} // namespace

void set_mode(Mode mode) {
    g_mode = mode;
    if (g_open) apply(g_open);
}
Mode mode() { return Mode(g_mode.load()); }
void set_blowing(bool blowing) { g_blowing = blowing; }
bool take_failure() { return g_failed.exchange(false); }
const retro_microphone_interface* iface() { return &kIface; }

} // namespace Microphone
