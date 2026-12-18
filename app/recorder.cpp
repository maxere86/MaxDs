#include "recorder.h"
#include "i18n.h"

#include <cmath>
#include <cstdio>
#include <cstring>

#ifdef _WIN32
#include <windows.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <mferror.h>
#endif

namespace {
constexpr unsigned kAudioRate = 48000; // AAC solo admite 44,1 o 48 kHz
constexpr size_t kMaxQueuedVideo = 20;  // más atraso que esto: se descartan fotogramas

#ifdef _WIN32
std::wstring widen(const std::string& s) {
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0);
    std::wstring w(n > 0 ? n - 1 : 0, L'\0');
    if (n > 1) MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, w.data(), n);
    return w;
}
template <typename T> void release(T*& p) { if (p) { p->Release(); p = nullptr; } }
#endif
} // namespace

Recorder::~Recorder() { stop(); }

bool Recorder::start(const std::string& path_utf8, int width, int height, double fps, double audio_rate, std::string& error) {
    stop();
#ifndef _WIN32
    error = I18n::tr("solo disponible en Windows");
    return false;
#else
    path_ = path_utf8;
    width_ = width & ~1;
    height_ = height & ~1;
    fps_ = fps > 1 ? fps : 60.0;
    audio_rate_ = audio_rate > 1000 ? audio_rate : 48000.0;
    core_frames_ = audio_out_frames_ = 0;
    last_pushed_ = -1;
    resample_pos_ = 0.0;
    last_l_ = last_r_ = 0;
    stopping_ = started_ = start_ok_ = false;
    jobs_.clear();
    thread_ = std::thread(&Recorder::worker, this);
    std::unique_lock<std::mutex> g(lock_);
    started_cv_.wait(g, [this] { return started_; });
    if (!start_ok_) {
        g.unlock();
        thread_.join();
        error = start_error_;
        return false;
    }
    running_ = true;
    return true;
#endif
}

void Recorder::stop() {
    if (!thread_.joinable()) return;
    {
        std::lock_guard<std::mutex> g(lock_);
        stopping_ = true;
    }
    wake_.notify_all();
    thread_.join();
    running_ = false;
}

void Recorder::push_video(std::vector<uint8_t>&& rgba) {
    if (!running_ || rgba.size() != size_t(width_) * height_ * 4) return;
    int64_t index = core_frames_ > 0 ? core_frames_ - 1 : 0;
    if (index == last_pushed_) return; // en pausa: mismo fotograma
    last_pushed_ = index;
    std::lock_guard<std::mutex> g(lock_);
    size_t queued = 0;
    for (const Job& j : jobs_) queued += j.video;
    if (queued >= kMaxQueuedVideo) return; // el codificador no da abasto: se salta este
    jobs_.push_back({true, std::move(rgba), int64_t(std::llround(index * 1e7 / fps_))});
    wake_.notify_one();
}

void Recorder::push_audio(const int16_t* stereo, size_t frames) {
    if (!running_ || frames == 0) return;
    // Remuestreo lineal de la frecuencia del núcleo a 48 kHz.
    const double step = audio_rate_ / kAudioRate;
    std::vector<uint8_t> out;
    out.reserve(size_t(frames / step + 2) * 4);
    double pos = resample_pos_;
    while (pos < double(frames)) {
        size_t i = size_t(pos);
        double t = pos - double(i);
        int16_t l0 = i == 0 ? last_l_ : stereo[(i - 1) * 2], r0 = i == 0 ? last_r_ : stereo[(i - 1) * 2 + 1];
        int16_t l1 = stereo[i * 2], r1 = stereo[i * 2 + 1];
        int16_t s[2] = {int16_t(l0 + (l1 - l0) * t), int16_t(r0 + (r1 - r0) * t)};
        const uint8_t* b = reinterpret_cast<const uint8_t*>(s);
        out.insert(out.end(), b, b + 4);
        pos += step;
    }
    resample_pos_ = pos - double(frames);
    last_l_ = stereo[(frames - 1) * 2];
    last_r_ = stereo[(frames - 1) * 2 + 1];
    if (out.empty()) return;
    int64_t time = int64_t(std::llround(audio_out_frames_ * 1e7 / kAudioRate));
    audio_out_frames_ += int64_t(out.size() / 4);
    std::lock_guard<std::mutex> g(lock_);
    jobs_.push_back({false, std::move(out), time});
    wake_.notify_one();
}

void Recorder::worker() {
#ifdef _WIN32
    auto fail = [this](const char* what, HRESULT hr) {
        char buf[160];
        std::snprintf(buf, sizeof(buf), "%s (0x%08lX)", what, static_cast<unsigned long>(hr));
        std::lock_guard<std::mutex> g(lock_);
        start_error_ = buf;
        start_ok_ = false;
        started_ = true;
        started_cv_.notify_all();
    };
    HRESULT co = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    HRESULT hr = MFStartup(MF_VERSION);
    if (FAILED(hr)) { fail(I18n::tr("no se pudo iniciar Media Foundation"), hr); if (SUCCEEDED(co)) CoUninitialize(); return; }

    IMFAttributes* attrs = nullptr;
    IMFSinkWriter* writer = nullptr;
    IMFMediaType *v_out = nullptr, *v_in = nullptr, *a_out = nullptr, *a_in = nullptr;
    DWORD v_stream = 0, a_stream = 0;
    UINT32 fps_num = UINT32(std::llround(fps_ * 1000)), fps_den = 1000;
    UINT32 bitrate = UINT32(std::min(40e6, std::max(4e6, width_ * double(height_) * fps_ * 0.12)));

    MFCreateAttributes(&attrs, 2);
    attrs->SetUINT32(MF_READWRITE_ENABLE_HARDWARE_TRANSFORMS, TRUE);
    attrs->SetUINT32(MF_SINK_WRITER_DISABLE_THROTTLING, TRUE);
    std::wstring wpath = widen(path_);
    hr = MFCreateSinkWriterFromURL(wpath.c_str(), nullptr, attrs, &writer);
    if (SUCCEEDED(hr)) {
        MFCreateMediaType(&v_out);
        v_out->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
        v_out->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_H264);
        v_out->SetUINT32(MF_MT_AVG_BITRATE, bitrate);
        v_out->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
        MFSetAttributeSize(v_out, MF_MT_FRAME_SIZE, width_, height_);
        MFSetAttributeRatio(v_out, MF_MT_FRAME_RATE, fps_num, fps_den);
        MFSetAttributeRatio(v_out, MF_MT_PIXEL_ASPECT_RATIO, 1, 1);
        hr = writer->AddStream(v_out, &v_stream);
    }
    if (SUCCEEDED(hr)) {
        MFCreateMediaType(&v_in);
        v_in->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
        v_in->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_RGB32);
        v_in->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
        v_in->SetUINT32(MF_MT_DEFAULT_STRIDE, UINT32(width_ * 4)); // positivo: de arriba abajo
        MFSetAttributeSize(v_in, MF_MT_FRAME_SIZE, width_, height_);
        MFSetAttributeRatio(v_in, MF_MT_FRAME_RATE, fps_num, fps_den);
        MFSetAttributeRatio(v_in, MF_MT_PIXEL_ASPECT_RATIO, 1, 1);
        hr = writer->SetInputMediaType(v_stream, v_in, nullptr);
        if (FAILED(hr)) { fail(I18n::tr("el codificador de vídeo H.264 no acepta la imagen"), hr); goto done; }
    }
    if (SUCCEEDED(hr)) {
        MFCreateMediaType(&a_out);
        a_out->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio);
        a_out->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_AAC);
        a_out->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, 16);
        a_out->SetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, kAudioRate);
        a_out->SetUINT32(MF_MT_AUDIO_NUM_CHANNELS, 2);
        a_out->SetUINT32(MF_MT_AUDIO_AVG_BYTES_PER_SECOND, 24000); // 192 kbit/s
        hr = writer->AddStream(a_out, &a_stream);
    }
    if (SUCCEEDED(hr)) {
        MFCreateMediaType(&a_in);
        a_in->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio);
        a_in->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_PCM);
        a_in->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, 16);
        a_in->SetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, kAudioRate);
        a_in->SetUINT32(MF_MT_AUDIO_NUM_CHANNELS, 2);
        a_in->SetUINT32(MF_MT_AUDIO_BLOCK_ALIGNMENT, 4);
        a_in->SetUINT32(MF_MT_AUDIO_AVG_BYTES_PER_SECOND, kAudioRate * 4);
        hr = writer->SetInputMediaType(a_stream, a_in, nullptr);
    }
    if (SUCCEEDED(hr)) hr = writer->BeginWriting();
    if (FAILED(hr)) {
        fail(I18n::tr("no se pudo crear el vídeo"), hr);
        goto done;
    }
    {
        std::lock_guard<std::mutex> g(lock_);
        start_ok_ = true;
        started_ = true;
    }
    started_cv_.notify_all();

    {
        const LONGLONG frame_duration = LONGLONG(std::llround(1e7 / fps_));
        for (;;) {
            Job job;
            {
                std::unique_lock<std::mutex> g(lock_);
                wake_.wait(g, [this] { return stopping_ || !jobs_.empty(); });
                if (jobs_.empty()) break; // parar con la cola vacía
                job = std::move(jobs_.front());
                jobs_.pop_front();
            }
            IMFMediaBuffer* buffer = nullptr;
            IMFSample* sample = nullptr;
            DWORD size = DWORD(job.data.size());
            if (FAILED(MFCreateMemoryBuffer(size, &buffer))) continue;
            BYTE* dst = nullptr;
            buffer->Lock(&dst, nullptr, nullptr);
            if (job.video) { // RGBA -> BGRA (lo que Windows llama RGB32)
                const uint8_t* s = job.data.data();
                for (DWORD i = 0; i < size; i += 4) {
                    dst[i] = s[i + 2]; dst[i + 1] = s[i + 1]; dst[i + 2] = s[i]; dst[i + 3] = 255;
                }
            } else {
                std::memcpy(dst, job.data.data(), size);
            }
            buffer->Unlock();
            buffer->SetCurrentLength(size);
            MFCreateSample(&sample);
            sample->AddBuffer(buffer);
            sample->SetSampleTime(job.time);
            sample->SetSampleDuration(job.video ? frame_duration : LONGLONG(size / 4) * 10000000LL / kAudioRate);
            HRESULT w = writer->WriteSample(job.video ? v_stream : a_stream, sample);
            if (FAILED(w)) std::fprintf(stderr, "Grabación: no se pudo escribir (0x%08lX)\n", static_cast<unsigned long>(w));
            release(sample);
            release(buffer);
        }
        HRESULT f = writer->Finalize();
        std::printf("Vídeo %s: %s\n", SUCCEEDED(f) ? "guardado" : "NO SE PUDO TERMINAR", path_.c_str());
    }

done:
    release(a_in); release(a_out); release(v_in); release(v_out);
    release(writer); release(attrs);
    MFShutdown();
    if (SUCCEEDED(co)) CoUninitialize();
#endif
}
