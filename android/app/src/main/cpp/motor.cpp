// Ejecuta el juego en su propio hilo y conecta el núcleo libretro con Android.
// Kotlin (Motor.kt) da órdenes con las funciones JNI del final.
//
// Todo lo que toca el núcleo u OpenGL pasa en el hilo de emulación: las órdenes se encolan con run().

#include <android/log.h>
#include <android/native_window_jni.h>
#include <EGL/egl.h>
#include <aaudio/AAudio.h>
#include <dlfcn.h>
#include <jni.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <unistd.h>
#include <zlib.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <deque>
#include <functional>
#include <future>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "archivos.h"
#include "audio.h"
#include "libretro.h"
#include "logros.h"
#include "pantalla.h"

#define LOG(...) __android_log_print(ANDROID_LOG_INFO, "larpds", __VA_ARGS__)

namespace {

using Clock = std::chrono::steady_clock;

// ------------------------------------------------------------------ Núcleo
struct Core {
    void* lib = nullptr;
#define FN(name) decltype(&retro_##name) name = nullptr
    FN(set_environment); FN(set_video_refresh); FN(set_audio_sample); FN(set_audio_sample_batch);
    FN(set_input_poll); FN(set_input_state); FN(init); FN(deinit); FN(get_system_av_info);
    FN(load_game); FN(unload_game); FN(run); FN(reset); FN(serialize_size); FN(serialize); FN(unserialize);
    FN(cheat_reset); FN(cheat_set);
#undef FN
    void (*flush_save)() = nullptr;
    void save_now() { if (flush_save) flush_save(); }
    uint32_t (*read_memory)(uint32_t, uint8_t*, uint32_t) = nullptr;
    // Salas, solo en el de 3DS (cores/azahar_extras/maxds_extras.cpp)
    bool (*room_host)(const char*, const char*, int, const char*, int) = nullptr;
    bool (*room_join)(const char*, const char*, int, const char*) = nullptr;
    void (*room_leave)() = nullptr;
    void (*room_say)(const char*) = nullptr;
    int (*room_poll)(char*, int) = nullptr;
    int (*install_cia)(const char*) = nullptr;

    bool load(const char* name) {
        if (lib) return true;
        lib = dlopen(name, RTLD_NOW);
        if (!lib) { LOG("Núcleo: %s", dlerror()); return false; }
        bool ok = true;
        auto get = [&](auto& f, const char* symbol) {
            f = reinterpret_cast<std::remove_reference_t<decltype(f)>>(dlsym(lib, symbol));
            ok = ok && f;
        };
#define FN(name) get(name, "retro_" #name)
        FN(set_environment); FN(set_video_refresh); FN(set_audio_sample); FN(set_audio_sample_batch);
        FN(set_input_poll); FN(set_input_state); FN(init); FN(deinit); FN(get_system_av_info);
        FN(load_game); FN(unload_game); FN(run); FN(reset); FN(serialize_size); FN(serialize); FN(unserialize);
        FN(cheat_reset); FN(cheat_set);
#undef FN
        if (!ok) LOG("Núcleo: %s no está completo", name);
        // Solo los tiene el de DS; el de 3DS escribe las partidas al momento.
        flush_save = reinterpret_cast<decltype(flush_save)>(dlsym(lib, "maxds_flush_save"));
        read_memory = reinterpret_cast<decltype(read_memory)>(dlsym(lib, "maxds_read_memory"));
#define ROOM(name) room_##name = reinterpret_cast<decltype(room_##name)>(dlsym(lib, "maxds_room_" #name))
        ROOM(host); ROOM(join); ROOM(leave); ROOM(say); ROOM(poll);
#undef ROOM
        install_cia = reinterpret_cast<decltype(install_cia)>(dlsym(lib, "maxds_install_cia"));
        return ok;
    }
};

// ------------------------------------------------------------------ Llamadas a Kotlin (Motor.kt)
JavaVM* vm = nullptr;
jclass motor_class = nullptr;
jmethodID on_request = nullptr, on_notice = nullptr, on_rumble = nullptr;
thread_local JNIEnv* thread_env = nullptr; // solo lo tiene el hilo de emulación

jbyteArray bytes(const std::string& s) { // NewStringUTF no admite todo el UTF-8 (emojis): lo decodifica Kotlin
    jbyteArray a = thread_env->NewByteArray(jsize(s.size()));
    thread_env->SetByteArrayRegion(a, 0, jsize(s.size()), reinterpret_cast<const jbyte*>(s.data()));
    return a;
}

void request(int id, const std::string& url, const std::string& post, const std::string& type) {
    thread_env->PushLocalFrame(8);
    thread_env->CallStaticVoidMethod(motor_class, on_request, jint(id), bytes(url), bytes(post), bytes(type));
    thread_env->PopLocalFrame(nullptr);
}

void notice(int type, const std::string& title, const std::string& text, const std::string& image) {
    thread_env->PushLocalFrame(8);
    thread_env->CallStaticVoidMethod(motor_class, on_notice, jint(type), bytes(title), bytes(text), bytes(image));
    thread_env->PopLocalFrame(nullptr);
}

// ------------------------------------------------------------------ Estado
// Un momento al que se puede volver.
struct Moment {
    uint64_t frame = 0;
    size_t size = 0;                    // sin comprimir
    std::vector<uint8_t> state;         // comprimido
    std::vector<uint32_t> image;        // 128x192
};

struct Engine {
    Core core;
    Audio audio;
    Screen screen;
    std::thread thread;

    std::mutex lock;
    std::condition_variable wake;
    std::deque<std::function<void()>> tasks;
    bool quit = false;
    bool paused = true;
    bool playing = false; // hay un juego abierto (solo hilo de emulación)

    std::map<std::string, std::string> options;
    std::string system_dir, save_dir;

    std::mutex layout_lock;
    Rect top, bottom;
    std::atomic<int> filter{0};

    std::atomic<uint32_t> buttons{0};            // bit = RETRO_DEVICE_ID_JOYPAD_*
    std::atomic<int> touch{-1};                  // y << 16 | x, o -1 si no se toca
    // Lo recién pulsado se mantiene al menos kHoldFrames fotogramas: muchos juegos van a 30 por segundo y
    // miran los botones cada dos, así que un toque muy corto se perdería.
    std::atomic<uint32_t> tapped_buttons{0};
    std::atomic<int> tapped{-1};
    std::atomic<int> stick_x{0}, stick_y{0};     // stick derecho: cursor táctil (DS) o C (New 3DS)
    std::atomic<int> pad_x{0}, pad_y{0};         // botón deslizante de la 3DS
    uint32_t frame_buttons = 0, held_buttons = 0;
    int frame_touch = -1, held_touch = -1;
    int button_frames = 0, touch_frames = 0;

    std::atomic<float> speed{1.0f};              // 0 = sin límite
    double fps = 59.8261;
    std::atomic<float> measured_fps{0}, measured_ms{0};
    std::vector<uint32_t> image; // solo con el núcleo de DS

    // Más resolución: el núcleo dibuja con la gráfica en un framebuffer de Screen.
    retro_hw_render_callback hw{};
    int scale = 1;

    bool n3ds = false;
    int game_fd = -1;                            // 3DS: el juego se lee mientras se juega
    std::string message;                         // lo último que avisó el núcleo
    std::atomic<bool> closed{false};             // 3DS: el propio programa ha pedido cerrarse

    // Micrófono: 0 = apagado, 1 = soplar con un botón, 2 = el del móvil
    std::atomic<int> mic_mode{0};
    std::atomic<bool> blowing{false};

    // Rebobinar (solo hilo de emulación; el último se comprime aparte)
    bool rewind = false;
    uint64_t frame = 0;
    std::deque<Moment> moments;
    std::future<Moment> compressing;
};

Engine* g = nullptr;
std::mutex g_lock; // protege la creación y el cierre

// ------------------------------------------------------------------ Funciones que llama el núcleo
void core_log(retro_log_level level, const char* fmt, ...) {
    if (level == RETRO_LOG_DEBUG) return;
    va_list args;
    va_start(args, fmt);
    __android_log_vprint(level >= RETRO_LOG_ERROR ? ANDROID_LOG_ERROR : ANDROID_LOG_INFO, "larpds", fmt, args);
    va_end(args);
}

// El juego enciende el micrófono cuando escucha y lo apaga después.
} // namespace
struct retro_microphone { AAudioStream* stream = nullptr; bool on = false; };
namespace {
retro_microphone the_mic;

retro_microphone_t* mic_open(const retro_microphone_params_t*) { return &the_mic; }

bool mic_set(retro_microphone_t* m, bool on) {
    if (on == m->on) return true;
    m->on = on;
    if (m->stream) AAudioStream_close(m->stream);
    m->stream = nullptr;
    if (!on || g->mic_mode != 2) return true;
    AAudioStreamBuilder* b = nullptr;
    if (AAudio_createStreamBuilder(&b) != AAUDIO_OK) return false;
    AAudioStreamBuilder_setDirection(b, AAUDIO_DIRECTION_INPUT);
    AAudioStreamBuilder_setFormat(b, AAUDIO_FORMAT_PCM_I16);
    AAudioStreamBuilder_setChannelCount(b, 1);
    AAudioStreamBuilder_setSampleRate(b, 48000);
    AAudioStreamBuilder_setPerformanceMode(b, AAUDIO_PERFORMANCE_MODE_LOW_LATENCY);
    aaudio_result_t r = AAudioStreamBuilder_openStream(b, &m->stream);
    AAudioStreamBuilder_delete(b);
    if (r == AAUDIO_OK) r = AAudioStream_requestStart(m->stream);
    else m->stream = nullptr;
    LOG("Micrófono: %s", AAudio_convertResultToText(r));
    return r == AAUDIO_OK;
}

void mic_close(retro_microphone_t* m) { mic_set(m, false); }

int mic_read(retro_microphone_t* m, int16_t* out, size_t count) {
    if (!m->on) return 0;
    if (m->stream) {
        aaudio_result_t n = AAudioStream_read(m->stream, out, int32_t(count), 0); // sin esperar
        if (n < 0) return 0;
        // El micrófono de un móvil da muy poco volumen para lo que espera un juego de DS.
        for (int i = 0; i < n; ++i) out[i] = int16_t(std::clamp(out[i] * 8, -32768, 32767));
        return n;
    }
    static uint32_t noise = 1;
    for (size_t i = 0; i < count; ++i) { // soplar es ruido fuerte
        noise = noise * 1664525 + 1013904223;
        out[i] = g->blowing ? int16_t(noise >> 16) : 0;
    }
    return int(count);
}

// El cartucho de vibración da golpes sueltos: Kotlin vibra un instante con cada aviso.
bool rumble(unsigned, retro_rumble_effect, uint16_t strength) {
    static Clock::time_point last;
    if (strength && Clock::now() - last > std::chrono::milliseconds(40)) {
        last = Clock::now();
        thread_env->CallStaticVoidMethod(motor_class, on_rumble);
    }
    return true;
}

bool environment(unsigned cmd, void* data) {
    switch (cmd) {
    case RETRO_ENVIRONMENT_GET_LOG_INTERFACE:
        static_cast<retro_log_callback*>(data)->log = core_log;
        return true;
    case RETRO_ENVIRONMENT_GET_SYSTEM_DIRECTORY:
        *static_cast<const char**>(data) = g->system_dir.c_str();
        return true;
    case RETRO_ENVIRONMENT_GET_SAVE_DIRECTORY:
        *static_cast<const char**>(data) = g->save_dir.c_str();
        return true;
    case RETRO_ENVIRONMENT_GET_VARIABLE: {
        auto* var = static_cast<retro_variable*>(data);
        auto it = g->options.find(var->key);
        var->value = it == g->options.end() ? nullptr : it->second.c_str();
        return var->value != nullptr;
    }
    case RETRO_ENVIRONMENT_GET_VARIABLE_UPDATE:
        *static_cast<bool*>(data) = false;
        return true;
    case RETRO_ENVIRONMENT_SET_PIXEL_FORMAT:
        return *static_cast<const retro_pixel_format*>(data) == RETRO_PIXEL_FORMAT_XRGB8888;
    case RETRO_ENVIRONMENT_SET_MESSAGE:
        g->message = static_cast<const retro_message*>(data)->msg;
        LOG("Aviso: %s", g->message.c_str());
        if (g->message.rfind("Fatal Error encountered (16)", 0) == 0) g->closed = true; // ShutdownRequested
        return true;
    case RETRO_ENVIRONMENT_SET_HW_RENDER: {
        auto* hw = static_cast<retro_hw_render_callback*>(data);
        if ((hw->context_type != RETRO_HW_CONTEXT_OPENGLES_VERSION && hw->context_type != RETRO_HW_CONTEXT_OPENGLES3) || !g->screen.init() ||
            g->screen.gles_version() < int(hw->version_major * 10 + hw->version_minor)) {
            LOG("Sin OpenGL ES %u.%u", hw->version_major, hw->version_minor);
            return false;
        }
        hw->get_current_framebuffer = [] { return uintptr_t(g->screen.hw_framebuffer(g->scale)); };
        hw->get_proc_address = [](const char* name) { return reinterpret_cast<retro_proc_address_t>(eglGetProcAddress(name)); };
        g->hw = *hw;
        return true;
    }
    case RETRO_ENVIRONMENT_GET_VFS_INTERFACE: {
        if (!g->n3ds) return false;
        auto* info = static_cast<retro_vfs_interface_info*>(data);
        info->required_interface_version = 2;
        info->iface = files_interface();
        return true;
    }
    case RETRO_ENVIRONMENT_GET_MICROPHONE_INTERFACE: {
        auto* mic = static_cast<retro_microphone_interface*>(data);
        mic->interface_version = RETRO_MICROPHONE_INTERFACE_VERSION;
        mic->open_mic = mic_open;
        mic->close_mic = mic_close;
        mic->get_params = [](const retro_microphone_t*, retro_microphone_params_t* p) { p->rate = 48000; return true; };
        mic->set_mic_state = mic_set;
        mic->get_mic_state = [](const retro_microphone_t* m) { return m->on; };
        mic->read_mic = mic_read;
        return true;
    }
    case RETRO_ENVIRONMENT_GET_RUMBLE_INTERFACE:
        static_cast<retro_rumble_interface*>(data)->set_rumble_state = rumble;
        return true;
    case RETRO_ENVIRONMENT_SET_VARIABLES:
    case RETRO_ENVIRONMENT_SET_GEOMETRY:
        return true;
    default:
        return false;
    }
}

void video(const void* data, unsigned w, unsigned h, size_t pitch) {
    if (!data || data == RETRO_HW_FRAME_BUFFER_VALID || g->n3ds || w != 256 || h != 384) return;
    for (unsigned y = 0; y < h; ++y)
        std::memcpy(&g->image[y * 256], static_cast<const char*>(data) + y * pitch, 256 * 4);
}

void audio_sample(int16_t, int16_t) {}
size_t audio_batch(const int16_t* data, size_t frames) {
    g->audio.write(data, frames, g->speed == 1.0f);
    return frames;
}

void input_poll() {
    constexpr int kHoldFrames = 3;
    if (uint32_t fresh = g->tapped_buttons.exchange(0)) {
        g->held_buttons = fresh;
        g->button_frames = kHoldFrames;
    } else if (g->button_frames > 0 && --g->button_frames == 0) {
        g->held_buttons = 0;
    }
    g->frame_buttons = g->buttons | g->held_buttons;
    if (int fresh = g->tapped.exchange(-1); fresh >= 0) {
        g->held_touch = fresh;
        g->touch_frames = kHoldFrames;
    } else if (g->touch_frames > 0 && --g->touch_frames == 0) {
        g->held_touch = -1;
    }
    int now = g->touch;
    g->frame_touch = now >= 0 ? now : g->held_touch;
}

int16_t input_state(unsigned port, unsigned device, unsigned index, unsigned id) {
    if (port != 0) return 0;
    if (device == RETRO_DEVICE_JOYPAD) return (g->frame_buttons >> id) & 1;
    if (device == RETRO_DEVICE_ANALOG && index == RETRO_DEVICE_INDEX_ANALOG_RIGHT)
        return int16_t(id == RETRO_DEVICE_ID_ANALOG_X ? g->stick_x : g->stick_y);
    if (device == RETRO_DEVICE_ANALOG && index == RETRO_DEVICE_INDEX_ANALOG_LEFT)
        return int16_t(id == RETRO_DEVICE_ID_ANALOG_X ? g->pad_x : g->pad_y);
    if (device == RETRO_DEVICE_POINTER && g->frame_touch >= 0) {
        // El núcleo espera la posición dentro de la imagen entera, de -0x7FFF a 0x7FFF.
        // Se apunta al centro del píxel para que el redondeo no lo desplace.
        const Format& f = g->screen.format;
        int x = f.bottom_x + (g->frame_touch & 0xFFFF), y = f.split + (g->frame_touch >> 16);
        switch (id) {
        case RETRO_DEVICE_ID_POINTER_PRESSED: return 1;
        case RETRO_DEVICE_ID_POINTER_X: return int16_t((2 * x + 1) * 0xFFFE / (2 * f.w) - 0x7FFF);
        case RETRO_DEVICE_ID_POINTER_Y: return int16_t((2 * y + 1) * 0xFFFE / (2 * f.h) - 0x7FFF);
        }
    }
    return 0;
}

// ------------------------------------------------------------------ Hilo de emulación
void present() {
    if (!g->screen.ready()) return;
    Rect top, bottom;
    {
        std::lock_guard l(g->layout_lock);
        top = g->top;
        bottom = g->bottom;
    }
    if (!g->screen.hw()) g->screen.upload(g->image.data());
    g->screen.draw(top, bottom, g->filter);
}

std::vector<uint32_t> capture() {
    if (g->screen.hw()) return g->screen.capture();
    std::vector<uint32_t> out = g->image;
    for (uint32_t& c : out) c |= 0xFF000000;
    return out;
}

// ---- Rebobinar: un estado cada 5 s de juego, los de los últimos 2 minutos.
constexpr uint64_t kMomentFrames = 300;
constexpr size_t kMoments = 24, kMomentBytes = 128 << 20;

void collect_moment(bool wait) {
    if (!g->compressing.valid()) return;
    if (!wait && g->compressing.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
    Moment m = g->compressing.get();
    if (!m.state.empty()) g->moments.push_back(std::move(m));
    size_t total = 0;
    for (auto& x : g->moments) total += x.state.size();
    while (g->moments.size() > kMoments || (total > kMomentBytes && g->moments.size() > 1)) {
        total -= g->moments.front().state.size();
        g->moments.pop_front();
    }
}

void record_moment() {
    collect_moment(false);
    if (++g->frame % kMomentFrames != 0 || !g->rewind || g->compressing.valid()) return;
    Moment m;
    m.frame = g->frame;
    std::vector<uint8_t> raw(g->core.serialize_size());
    if (raw.empty() || !g->core.serialize(raw.data(), raw.size())) return;
    std::vector<uint32_t> image = capture();
    m.image.resize(128 * 192);
    for (int y = 0; y < 192; ++y)
        for (int x = 0; x < 128; ++x) m.image[size_t(y) * 128 + x] = image[size_t(y) * 2 * 256 + x * 2];
    g->compressing = std::async(std::launch::async, [m = std::move(m), raw = std::move(raw)]() mutable {
        uLongf size = compressBound(raw.size());
        std::vector<uint8_t> out(size);
        if (compress2(out.data(), &size, raw.data(), raw.size(), 1) == Z_OK) {
            m.state.assign(out.begin(), out.begin() + long(size));
            m.size = raw.size();
        }
        return std::move(m);
    });
}

bool go_back(size_t index) {
    if (index >= g->moments.size()) return false;
    const Moment& m = g->moments[index];
    std::vector<uint8_t> raw(m.size);
    uLongf size = raw.size();
    if (uncompress(raw.data(), &size, m.state.data(), m.state.size()) != Z_OK || !g->core.unserialize(raw.data(), size)) return false;
    g->frame = m.frame;
    g->moments.erase(g->moments.begin() + long(index) + 1, g->moments.end()); // lo de después ya no ha pasado
    Logros::reset();
    return true;
}

void emulation_loop() {
    pthread_setname_np(pthread_self(), "emulacion");
    vm->AttachCurrentThread(&thread_env, nullptr);
    setpriority(PRIO_PROCESS, 0, -10);
    using namespace std::chrono;
    auto next = Clock::now(), last_present = next, stats = next;
    int frames = 0;
    double busy = 0;
    bool was_running = false;

    for (;;) {
        bool running;
        {
            std::unique_lock l(g->lock);
            for (;;) {
                while (!g->tasks.empty()) {
                    auto task = std::move(g->tasks.front());
                    g->tasks.pop_front();
                    l.unlock();
                    task();
                    l.lock();
                }
                if (g->quit) { vm->DetachCurrentThread(); return; }
                running = !g->paused && g->playing;
                if (running) break;
                if (was_running) { // recién pausado: callar y dejar la partida escrita
                    was_running = false;
                    l.unlock();
                    g->audio.set_playing(false);
                    if (g->playing) g->core.save_now();
                    l.lock();
                    continue;
                }
                if (g->wake.wait_for(l, seconds(1)) == std::cv_status::timeout) {
                    l.unlock();
                    Logros::idle();
                    l.lock();
                }
            }
        }
        if (!was_running) {
            was_running = true;
            g->audio.set_playing(true);
            next = stats = Clock::now();
            frames = 0;
            busy = 0;
        }

        auto start = Clock::now();
        g->core.run();
        Logros::frame();
        record_moment();
        ++frames;
        busy += duration<double, std::milli>(Clock::now() - start).count();

        const float speed = g->speed;
        auto now = Clock::now();
        // Con avance rápido no hace falta enseñar más imágenes de las que caben en la pantalla.
        if (speed == 1.0f || now - last_present > milliseconds(15)) {
            present();
            last_present = now;
        }
        if (speed > 0) {
            next += duration_cast<Clock::duration>(duration<double>(1.0 / (g->fps * speed)));
            now = Clock::now();
            if (now > next + milliseconds(100)) next = now; // muy retrasado: no intentar recuperar
            else std::this_thread::sleep_until(next);
        } else {
            next = Clock::now();
        }
        if (auto t = duration<double>(Clock::now() - stats).count(); t >= 1.0) {
            g->measured_fps = float(frames / t);
            g->measured_ms = float(busy / frames);
            static int second = 0;
            if (++second % 5 == 0) LOG("Ritmo: %.1f fps, %.1f ms por imagen", frames / t, busy / frames);
            stats = Clock::now();
            frames = 0;
            busy = 0;
        }
    }
}

// Ejecuta algo en el hilo de emulación sin esperar.
void post(std::function<void()> f) {
    {
        std::lock_guard l(g->lock);
        g->tasks.push_back(std::move(f));
    }
    g->wake.notify_all();
}

// Ejecuta algo en el hilo de emulación y espera a que termine.
template <typename F>
auto run(F&& f) -> decltype(f()) {
    using R = decltype(f());
    std::packaged_task<R()> task(std::forward<F>(f));
    auto result = task.get_future();
    {
        std::lock_guard l(g->lock);
        g->tasks.emplace_back([&task] { task(); });
    }
    g->wake.notify_all();
    return result.get();
}

// ------------------------------------------------------------------ Órdenes
// melonDS se fía de la cabecera: con un archivo dañado o a medias leería fuera de él y se cerraría la app.
bool valid_header(const uint8_t* rom, size_t size) {
    auto u32 = [&](size_t at) { uint32_t v; std::memcpy(&v, rom + at, 4); return uint64_t(v); };
    auto fits = [&](size_t offset_at, size_t size_at) { return u32(offset_at) + u32(size_at) <= size; };
    return u32(0x20) >= 0x200 && u32(0x2C) > 0 && fits(0x20, 0x2C) && fits(0x30, 0x3C) // programas de los dos procesadores
        && fits(0x40, 0x44) && fits(0x48, 0x4C) && u32(0x68) < size;                    // índice de archivos e icono
}

void connect_core() {
    Core& c = g->core;
    c.set_environment(environment);
    c.set_video_refresh(video);
    c.set_audio_sample(audio_sample);
    c.set_audio_sample_batch(audio_batch);
    c.set_input_poll(input_poll);
    c.set_input_state(input_state);
    c.init();
}

void start_playing() {
    retro_system_av_info av{};
    g->core.get_system_av_info(&av);
    g->fps = av.timing.fps;
    g->playing = true;
    g->audio.open(av.timing.sample_rate);
}

// Sin la marca "NoCrypto" en la cabecera NCCH, el juego sigue cifrado.
bool encrypted_3ds(int fd) {
    uint8_t h[0x200];
    off_t at = 0;
    for (int i = 0; i < 2; i++) {
        if (pread(fd, h, sizeof h, at) != ssize_t(sizeof h)) return false;
        if (!std::memcmp(h + 0x100, "NCCH", 4)) return !(h[0x18F] & 4);
        if (std::memcmp(h + 0x100, "NCSD", 4)) return false;
        uint32_t units;
        std::memcpy(&units, h + 0x120, 4);
        at = off_t(units) * 0x200;
    }
    return false;
}

// Los juegos de 3DS ocupan gigas: el núcleo los va leyendo de `fd` con archivos.cpp.
std::string load_3ds(int fd, const std::string& name) {
    if (lseek(fd, 0, SEEK_END) < 0x200) return "permiso"; // carpetas de la nube: no dejan leer salteado
    Core& c = g->core;
    if (!c.load("libazahar_libretro.so")) return "nucleo3ds";
    g->game_fd = fd;
    std::string path = "/larpds/" + name;
    files_set_game(path.c_str(), fd);
    connect_core();
    retro_game_info info{};
    info.path = path.c_str();
    bool ok = c.load_game(&info);
    if (ok) {
        g->message.clear();
        if (g->hw.context_reset) g->hw.context_reset(); // aquí es donde se carga de verdad
        ok = g->hw.context_reset && g->message.empty();
        if (!ok) c.unload_game();
    }
    if (!ok) {
        c.deinit();
        return encrypted_3ds(fd) ? "cifrado" : g->message.empty() && !g->hw.context_reset ? "grafica" : "invalido3ds";
    }
    start_playing();
    return "";
}

// `fd`: el juego ya abierto (Android no da rutas, sino permisos por archivo). Devuelve "" o el error.
std::string load_game(int fd, const std::string& name, std::string& rom_hash) {
    struct stat st{};
    if (fstat(fd, &st) != 0 || st.st_size < 0x1000) return "invalido";
    size_t size = size_t(st.st_size);
    std::vector<char> copy;
    void* data = mmap(nullptr, size, PROT_READ, MAP_PRIVATE, fd, 0);
    if (data == MAP_FAILED) { // algunas carpetas (nube, USB) no se pueden proyectar en memoria
        data = nullptr;
        copy.resize(size);
        size_t done = 0;
        while (done < size) {
            ssize_t n = read(fd, copy.data() + done, size - done);
            if (n <= 0) return "lectura";
            done += size_t(n);
        }
    }
    if (!valid_header(reinterpret_cast<const uint8_t*>(data ? data : copy.data()), size)) {
        if (data) munmap(data, size);
        return "invalido";
    }
    if (g->options.count("logros"))
        rom_hash = Logros::hash(reinterpret_cast<const uint8_t*>(data ? data : copy.data()), size);
    Core& c = g->core;
    if (!c.load("libmelonds_libretro.so")) {
        if (data) munmap(data, size);
        return "nucleo";
    }
    connect_core();
    retro_game_info info{};
    info.path = name.c_str();
    info.data = data ? data : copy.data();
    info.size = size;
    bool ok = c.load_game(&info); // el núcleo hace su propia copia
    if (data) munmap(data, size);
    if (!ok) { c.deinit(); return "invalido"; }
    if (g->hw.context_reset) g->hw.context_reset(); // si falla, el núcleo sigue con la imagen normal
    start_playing();
    return "";
}

bool save_state(const std::string& path) {
    if (!g->playing) return false;
    auto start = std::chrono::steady_clock::now();
    g->core.save_now(); // antes, para que el .sav no quede más nuevo que el estado
    size_t size = g->core.serialize_size();
    std::vector<char> data(size);
    if (size == 0 || !g->core.serialize(data.data(), size)) return false;
    auto ready = std::chrono::steady_clock::now();
    // Comprimido (19 MB quedan en unos 2) y con archivo temporal: nunca queda uno a medias.
    std::string tmp = path + ".tmp";
    gzFile f = gzopen(tmp.c_str(), g->n3ds ? "wbT" : "wb1"); // el de 3DS ya sale comprimido del núcleo: tal cual
    if (!f) return false;
    gzbuffer(f, 1 << 20);
    bool ok = gzwrite(f, data.data(), unsigned(size)) == int(size);
    ok = gzclose(f) == Z_OK && ok;
    using ms = std::chrono::milliseconds;
    LOG("Estado: %zu KB, %d ms en hacerlo y %d ms en escribirlo", size / 1024, int(std::chrono::duration_cast<ms>(ready - start).count()),
        int(std::chrono::duration_cast<ms>(std::chrono::steady_clock::now() - ready).count()));
    return ok && rename(tmp.c_str(), path.c_str()) == 0;
}

bool load_state(const std::string& path) {
    if (!g->playing) return false;
    gzFile f = gzopen(path.c_str(), "rb");
    if (!f) return false;
    std::vector<char> data;
    std::vector<char> chunk(1 << 20);
    int n;
    while ((n = gzread(f, chunk.data(), unsigned(chunk.size()))) > 0) data.insert(data.end(), chunk.begin(), chunk.begin() + n);
    gzclose(f);
    if (n != 0 || data.empty() || !g->core.unserialize(data.data(), data.size())) return false;
    g->core.save_now(); // el estado lleva dentro su partida: se escribe ya
    Logros::reset();
    return true;
}

// Instala un .cia sin abrir ningún juego. Devuelve lo de maxds_install_cia (0 = bien) o -1 sin motor, -3 si no se pudo leer entero.
int install_cia(int fd) {
    Core& c = g->core;
    if (!c.load("libazahar_libretro.so") || !c.install_cia) return -1;
    connect_core();
    // Azahar elige su carpeta al principio de retro_load_game: con una ruta vacía hace eso y no arranca nada.
    retro_game_info none{};
    none.path = "";
    if (c.load_game(&none)) c.unload_game();
    // El núcleo comprueba que el archivo exista; Android solo da un descriptor, así que se le enseña uno vacío en su lugar.
    std::string path = g->system_dir + "/instalando.cia";
    FILE* f = fopen(path.c_str(), "wb");
    if (!f) { c.deinit(); return 1; }
    fclose(f);
    files_set_strict(true);
    files_set_game(path.c_str(), fd);
    int status = c.install_cia(path.c_str());
    if (files_failed()) status = -3;
    files_set_game("", -1);
    files_set_strict(false);
    remove(path.c_str());
    c.deinit();
    LOG("Instalar .cia: %d", status);
    return status;
}

void stop_engine() {
    if (!g) return;
    run([] {
        Logros::stop();
        if (g->compressing.valid()) g->compressing.wait();
        if (g->playing) {
            g->audio.close();
            if (g->hw.context_destroy) g->hw.context_destroy();
            g->core.unload_game();
            g->core.deinit();
            g->playing = false;
        }
        g->screen.shutdown();
    });
    {
        std::lock_guard l(g->lock);
        g->quit = true;
    }
    g->wake.notify_all();
    g->thread.join();
    if (g->game_fd >= 0) {
        files_set_game("", -1);
        close(g->game_fd);
    }
    delete g;
    g = nullptr;
}

std::string str(JNIEnv* env, jstring s) {
    // GetStringUTFChars da el UTF-8 "modificado" de Java; para nombres con emojis se pide el normal.
    jclass cls = env->FindClass("java/lang/String");
    jmethodID bytes = env->GetMethodID(cls, "getBytes", "(Ljava/lang/String;)[B");
    jstring charset = env->NewStringUTF("UTF-8");
    auto array = static_cast<jbyteArray>(env->CallObjectMethod(s, bytes, charset));
    std::string out(size_t(env->GetArrayLength(array)), '\0');
    env->GetByteArrayRegion(array, 0, jsize(out.size()), reinterpret_cast<jbyte*>(out.data()));
    return out;
}

} // namespace

// ------------------------------------------------------------------ JNI (Motor.kt)
#define JNI(ret, name) extern "C" JNIEXPORT ret JNICALL Java_io_github_maxere86_larpds_Motor_##name
// Kotlin nunca llama a una orden mientras abre o cierra otro juego, pero por si acaso.
#define ENGINE(fallback) std::lock_guard guard(g_lock); if (!g) return fallback

extern "C" JNIEXPORT jint JNI_OnLoad(JavaVM* java, void*) {
    vm = java;
    JNIEnv* env = nullptr;
    vm->GetEnv(reinterpret_cast<void**>(&env), JNI_VERSION_1_6);
    motor_class = static_cast<jclass>(env->NewGlobalRef(env->FindClass("io/github/maxere86/larpds/Motor")));
    on_request = env->GetStaticMethodID(motor_class, "alPedir", "(I[B[B[B)V");
    on_notice = env->GetStaticMethodID(motor_class, "alAvisar", "(I[B[B[B)V");
    on_rumble = env->GetStaticMethodID(motor_class, "alVibrar", "()V");
    return JNI_VERSION_1_6;
}

// `options`: clave, valor, clave, valor… Las de "melonds_", "maxds_" y "citra_" son del núcleo; "consola" es ds o 3ds; "logros" es usuario\ntoken\nservidor.
JNI(jstring, abrir)(JNIEnv* env, jobject, jint fd, jstring name, jstring system_dir, jstring save_dir, jobjectArray options) {
    std::lock_guard guard(g_lock);
    stop_engine();
    g = new Engine;
    g->system_dir = str(env, system_dir);
    g->save_dir = str(env, save_dir);
    g->options = {{"melonds_layout", "vertical"}, {"melonds_swap", "no"}, {"melonds_consola", "DS"}};
    for (jsize i = 0; i + 1 < env->GetArrayLength(options); i += 2)
        g->options[str(env, static_cast<jstring>(env->GetObjectArrayElement(options, i)))] =
            str(env, static_cast<jstring>(env->GetObjectArrayElement(options, i + 1)));
    g->n3ds = g->options["consola"] == "3ds";
    if (g->n3ds) g->screen.format = kFormat3DS;
    g->image.assign(size_t(g->screen.format.w) * g->screen.format.h, 0xFF000000); // negro hasta la primera imagen
    g->scale = std::clamp(std::atoi(g->options[g->n3ds ? "citra_resolution_factor" : "melonds_resolucion"].c_str()), 1, 8);
    g->mic_mode = std::atoi(g->options["microfono"].c_str());
    g->rewind = g->options["rebobinar"] == "si";
    g->thread = std::thread(emulation_loop);
    std::string game = str(env, name), rom_hash;
    std::string error = run([&] { return g->n3ds ? load_3ds(fd, game) : load_game(fd, game, rom_hash); });
    if (g->game_fd != fd) close(fd);
    if (!error.empty()) stop_engine();
    else if (!rom_hash.empty()) run([&] {
        std::string v = g->options["logros"];
        size_t a = v.find('\n'), b = v.find('\n', a + 1);
        Logros::start({[](uint32_t at, uint8_t* out, uint32_t n) { return g->core.read_memory(at, out, n); }, request, notice},
                      rom_hash, v.substr(0, a), v.substr(a + 1, b - a - 1), v.substr(b + 1));
    });
    return env->NewStringUTF(error.c_str());
}

// Tarda. Con un juego abierto no hace nada (-2). El avance se mira con instalado().
JNI(jint, instalar)(JNIEnv* env, jobject, jint fd, jstring system_dir, jstring save_dir, jobjectArray options) {
    std::lock_guard guard(g_lock);
    if (g && run([] { return g->playing; })) { close(fd); return -2; }
    stop_engine();
    g = new Engine;
    g->system_dir = str(env, system_dir);
    g->save_dir = str(env, save_dir);
    for (jsize i = 0; i + 1 < env->GetArrayLength(options); i += 2)
        g->options[str(env, static_cast<jstring>(env->GetObjectArrayElement(options, i)))] =
            str(env, static_cast<jstring>(env->GetObjectArrayElement(options, i + 1)));
    g->n3ds = true;
    g->screen.format = kFormat3DS;
    g->thread = std::thread(emulation_loop);
    int status = run([fd] { return install_cia(fd); });
    close(fd);
    stop_engine();
    return status;
}
JNI(jfloat, instalado)(JNIEnv*, jobject) { return files_progress(); }

JNI(jboolean, cerrado)(JNIEnv*, jobject) { return g && g->closed; }

JNI(void, cerrar)(JNIEnv*, jobject) {
    std::lock_guard guard(g_lock);
    stop_engine();
}

JNI(void, superficie)(JNIEnv* env, jobject, jobject surface) {
    ENGINE();
    ANativeWindow* w = surface ? ANativeWindow_fromSurface(env, surface) : nullptr;
    // Hay que esperar: al volver de aquí, Android destruye la ventana.
    run([w] {
        g->screen.set_window(w);
        present();
    });
}

JNI(void, pantallas)(JNIEnv* env, jobject, jfloatArray r) {
    ENGINE();
    float v[8];
    env->GetFloatArrayRegion(r, 0, 8, v);
    {
        std::lock_guard l(g->layout_lock);
        g->top = {v[0], v[1], v[2], v[3]};
        g->bottom = {v[4], v[5], v[6], v[7]};
    }
    run([] { present(); });
}

JNI(void, filtro)(JNIEnv*, jobject, jint n) { ENGINE(); g->filter = n; run([] { present(); }); }
JNI(void, botones)(JNIEnv*, jobject, jint mask) { ENGINE(); g->tapped_buttons |= uint32_t(mask) & ~g->buttons.load(); g->buttons = uint32_t(mask); }
JNI(void, tactil)(JNIEnv*, jobject, jint x, jint y) {
    ENGINE();
    int pos = x < 0 ? -1 : y << 16 | x;
    if (pos >= 0 && g->touch < 0) g->tapped = pos;
    g->touch = pos;
}
JNI(void, cursor)(JNIEnv*, jobject, jfloat x, jfloat y) {
    ENGINE();
    g->stick_x = int(x * 32767);
    g->stick_y = int(y * 32767);
}
JNI(void, palanca)(JNIEnv*, jobject, jfloat x, jfloat y) {
    ENGINE();
    g->pad_x = int(x * 32767);
    g->pad_y = int(y * 32767);
}
JNI(void, volumen)(JNIEnv*, jobject, jfloat v) { ENGINE(); g->audio.set_volume(v); }
JNI(void, velocidad)(JNIEnv*, jobject, jfloat v) { ENGINE(); g->speed = v; }
JNI(void, pausa)(JNIEnv*, jobject, jboolean on) {
    ENGINE();
    {
        std::lock_guard l(g->lock);
        g->paused = on;
    }
    g->wake.notify_all();
}
JNI(void, reiniciar)(JNIEnv*, jobject) { ENGINE(); run([] { if (g->playing) { g->core.reset(); Logros::reset(); } }); }
JNI(jboolean, guardarEstado)(JNIEnv* env, jobject, jstring path) {
    ENGINE(JNI_FALSE);
    std::string p = str(env, path);
    return run([&] { return save_state(p); });
}
JNI(jboolean, cargarEstado)(JNIEnv* env, jobject, jstring path) {
    ENGINE(JNI_FALSE);
    std::string p = str(env, path);
    return run([&] { return load_state(p); });
}
JNI(jfloat, ritmo)(JNIEnv*, jobject) { ENGINE(0); return g->measured_fps; }

JNI(void, soplar)(JNIEnv*, jobject, jboolean on) { ENGINE(); g->blowing = on; }

// Sustituye todos los trucos por estos (solo los encendidos).
JNI(void, trucos)(JNIEnv* env, jobject, jobjectArray codes) {
    ENGINE();
    std::vector<std::string> list;
    for (jsize i = 0; i < env->GetArrayLength(codes); ++i)
        list.push_back(str(env, static_cast<jstring>(env->GetObjectArrayElement(codes, i))));
    run([&] {
        if (!g->playing) return;
        g->core.cheat_reset();
        for (size_t i = 0; i < list.size(); ++i) g->core.cheat_set(unsigned(i), true, list[i].c_str());
        LOG("Trucos encendidos: %zu", list.size());
    });
}

jintArray pixels(JNIEnv* env, const std::vector<uint32_t>& v) {
    jintArray a = env->NewIntArray(jsize(v.size()));
    env->SetIntArrayRegion(a, 0, jsize(v.size()), reinterpret_cast<const jint*>(v.data()));
    return a;
}

JNI(jintArray, captura)(JNIEnv* env, jobject) {
    ENGINE(nullptr);
    return pixels(env, run([] { return capture(); }));
}

JNI(void, fondo)(JNIEnv* env, jobject, jintArray image, jint w, jint h) {
    ENGINE();
    std::vector<uint32_t> v(size_t(w) * size_t(h));
    if (!v.empty()) env->GetIntArrayRegion(image, 0, jsize(v.size()), reinterpret_cast<jint*>(v.data()));
    for (uint32_t& c : v) c = (c & 0xFF00FF00) | (c >> 16 & 0xFF) | (c & 0xFF) << 16; // ARGB de Android a RGBA
    run([&] { g->screen.set_background(v.data(), w, h); present(); });
}

// Momentos a los que se puede volver: hace cuántos segundos de juego fue cada uno, del más viejo al más nuevo.
JNI(jintArray, momentos)(JNIEnv* env, jobject) {
    ENGINE(env->NewIntArray(0));
    return pixels(env, run([] {
        collect_moment(true);
        std::vector<uint32_t> v;
        for (auto& m : g->moments) v.push_back(uint32_t((g->frame - m.frame) / 60));
        return v;
    }));
}
JNI(jintArray, imagenMomento)(JNIEnv* env, jobject, jint i) {
    ENGINE(nullptr);
    return pixels(env, run([i] { return size_t(i) < g->moments.size() ? g->moments[size_t(i)].image : std::vector<uint32_t>(128 * 192); }));
}
JNI(jboolean, volverA)(JNIEnv*, jobject, jint i) { ENGINE(JNI_FALSE); return run([i] { return go_back(size_t(i)); }); }

JNI(void, respuesta)(JNIEnv* env, jobject, jint id, jint status, jbyteArray body) {
    std::string text(size_t(env->GetArrayLength(body)), '\0');
    env->GetByteArrayRegion(body, 0, jsize(text.size()), reinterpret_cast<jbyte*>(text.data()));
    ENGINE();
    post([id, status, text = std::move(text)]() mutable { Logros::response(id, status, std::move(text)); });
}
JNI(jbyteArray, logros)(JNIEnv* env, jobject) {
    ENGINE(env->NewByteArray(0));
    std::string s = run([] { return Logros::list(); });
    jbyteArray a = env->NewByteArray(jsize(s.size()));
    env->SetByteArrayRegion(a, 0, jsize(s.size()), reinterpret_cast<const jbyte*>(s.data()));
    return a;
}

// ---- Salas de 3DS
JNI(jboolean, salaCrear)(JNIEnv* env, jobject, jstring nick, jstring name, jint port, jstring password, jint slots) {
    std::string n = str(env, nick), r = str(env, name), p = str(env, password);
    ENGINE(JNI_FALSE);
    return run([&] { return g->playing && g->core.room_host && g->core.room_host(n.c_str(), r.c_str(), port, p.c_str(), slots); });
}
JNI(jboolean, salaEntrar)(JNIEnv* env, jobject, jstring nick, jstring address, jint port, jstring password) {
    std::string n = str(env, nick), a = str(env, address), p = str(env, password);
    ENGINE(JNI_FALSE);
    return run([&] { return g->playing && g->core.room_join && g->core.room_join(n.c_str(), a.c_str(), port, p.c_str()); });
}
JNI(void, salaSalir)(JNIEnv*, jobject) { ENGINE(); run([] { if (g->playing && g->core.room_leave) g->core.room_leave(); }); }
JNI(void, salaDecir)(JNIEnv* env, jobject, jstring message) {
    std::string m = str(env, message);
    ENGINE();
    if (g->core.room_say) g->core.room_say(m.c_str());
}
JNI(jbyteArray, salaMirar)(JNIEnv* env, jobject) { // no espera al hilo de emulación: el núcleo lleva su cerrojo
    ENGINE(env->NewByteArray(0));
    char text[16384];
    int n = g->core.room_poll ? g->core.room_poll(text, sizeof text) : 0;
    jbyteArray a = env->NewByteArray(n);
    env->SetByteArrayRegion(a, 0, n, reinterpret_cast<const jbyte*>(text));
    return a;
}
