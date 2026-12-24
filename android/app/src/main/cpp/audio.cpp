#include "audio.h"

#include <android/log.h>

#include <algorithm>
#include <cmath>
#include <cstring>

void Audio::open(double rate) {
    close();
    rate_ = rate;
    AAudioStreamBuilder* b = nullptr;
    if (AAudio_createStreamBuilder(&b) != AAUDIO_OK) return;
    AAudioStreamBuilder_setFormat(b, AAUDIO_FORMAT_PCM_I16);
    AAudioStreamBuilder_setChannelCount(b, 2);
    AAudioStreamBuilder_setSampleRate(b, 48000);
    AAudioStreamBuilder_setPerformanceMode(b, AAUDIO_PERFORMANCE_MODE_LOW_LATENCY);
    AAudioStreamBuilder_setDataCallback(b, on_data, this);
    AAudioStreamBuilder_setErrorCallback(b, on_error, this);
    aaudio_result_t r = AAudioStreamBuilder_openStream(b, &stream_);
    AAudioStreamBuilder_delete(b);
    if (r != AAUDIO_OK) {
        stream_ = nullptr;
        __android_log_print(ANDROID_LOG_ERROR, "larpds", "Sin sonido: %s", AAudio_convertResultToText(r));
        return;
    }
    // Dos ráfagas de margen: menos retraso sin cortes.
    AAudioStream_setBufferSizeInFrames(stream_, AAudioStream_getFramesPerBurst(stream_) * 2);
    filling_ = true;
    if (playing_) AAudioStream_requestStart(stream_);
}

void Audio::close() {
    if (stream_) AAudioStream_close(stream_); // espera a que termine la función que pide muestras
    stream_ = nullptr;
    written_ = 0;
    read_ = 0;
}

void Audio::set_playing(bool playing) {
    if (playing == playing_) return;
    playing_ = playing;
    if (!stream_) return;
    if (playing) AAudioStream_requestStart(stream_);
    else AAudioStream_requestPause(stream_);
}

void Audio::on_error(AAudioStream*, void* self, aaudio_result_t) {
    static_cast<Audio*>(self)->lost_ = true; // no se puede cerrar desde aquí: lo hace write()
}

aaudio_data_callback_result_t Audio::on_data(AAudioStream*, void* self, void* out, int32_t frames) {
    auto& a = *static_cast<Audio*>(self);
    auto* dst = static_cast<int16_t*>(out);
    size_t r = a.read_.load(std::memory_order_relaxed);
    size_t available = a.written_.load(std::memory_order_acquire) - r;
    if (a.filling_ && available >= kTarget) a.filling_ = false;
    size_t n = a.filling_ ? 0 : std::min(available, size_t(frames));
    const float vol = a.volume_;
    for (size_t i = 0; i < n; ++i) {
        const int16_t* s = &a.ring_[((r + i) & (kSize - 1)) * 2];
        dst[i * 2] = int16_t(s[0] * vol);
        dst[i * 2 + 1] = int16_t(s[1] * vol);
    }
    if (n < size_t(frames)) {
        std::memset(dst + n * 2, 0, (size_t(frames) - n) * 4);
        a.filling_ = true; // se quedó sin muestras: esperar a tener margen antes de seguir
    }
    a.read_.store(r + n, std::memory_order_release);
    return AAUDIO_CALLBACK_RESULT_CONTINUE;
}

void Audio::write(const int16_t* data, size_t frames, bool keep_sync) {
    if (lost_.exchange(false)) open(rate_);
    if (!stream_ || frames == 0) return;
    size_t w = written_.load(std::memory_order_relaxed);
    size_t used = w - read_.load(std::memory_order_acquire);
    double step = rate_ / 48000;
    if (keep_sync) step *= 1 + 0.005 * std::clamp((double(used) - double(kTarget)) / double(kTarget), -1.0, 1.0);

    // Interpolación lineal; la muestra -1 es la última del bloque anterior.
    size_t room = kSize - used;
    double pos = pos_;
    while (pos < double(frames) && room > 0) {
        size_t i = size_t(pos);
        float t = float(pos - double(i));
        const int16_t* cur = data + i * 2;
        const int16_t* prev = i == 0 ? last_ : cur - 2;
        int16_t* dst = &ring_[(w & (kSize - 1)) * 2];
        for (int c = 0; c < 2; ++c) dst[c] = int16_t(std::lround(prev[c] + (cur[c] - prev[c]) * t));
        ++w;
        --room;
        pos += step;
    }
    pos_ = std::max(0.0, pos - double(frames));
    if (room == 0) pos_ = 0; // lo que no cabe se descarta
    std::memcpy(last_, data + (frames - 1) * 2, 4);
    written_.store(w, std::memory_order_release);
}
