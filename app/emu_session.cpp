#include "emu_session.h"

#include "library.h"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iterator>

#include "i18n.h"
#include "paths.h"

namespace fs = std::filesystem;

namespace {

EmuSession* g_session = nullptr; // libretro usa callbacks C sin contexto

void RETRO_CALLCONV on_video_refresh(const void* data, unsigned width, unsigned height, size_t pitch) {
    if (!data || !g_session) return; // fotograma repetido: se reutiliza el anterior
    if (data == RETRO_HW_FRAME_BUFFER_VALID) {
        if (g_session->vulkan_active()) { // Vulkan: copiar su imagen a una textura de OpenGL
            unsigned tw = 0, th = 0;
            unsigned tex = g_session->vulkan_copy(width, height, tw, th);
            if (tex) g_session->video.present_external_frame(tex, tw, th, width, height);
            return;
        }
        g_session->video.present_hw_frame(width, height); // el núcleo ya dibujó en nuestro framebuffer
        return;
    }
    g_session->video.upload_frame(data, width, height, pitch, g_session->env().pixel_format);
}

void RETRO_CALLCONV on_audio_sample(int16_t left, int16_t right) {
    int16_t frame[2] = {left, right};
    if (g_session) { g_session->audio.push(frame, 1); g_session->recorder.push_audio(frame, 1); }
}

size_t RETRO_CALLCONV on_audio_sample_batch(const int16_t* data, size_t frames) {
    if (g_session) { g_session->audio.push(data, frames); g_session->recorder.push_audio(data, frames); }
    return frames;
}

void RETRO_CALLCONV on_input_poll() {}

int16_t RETRO_CALLCONV on_input_state(unsigned port, unsigned device, unsigned index, unsigned id) {
    return g_session ? g_session->input.state(port, device, index, id, g_session->video.viewport()) : 0;
}

} // namespace

EmuSession::EmuSession() { g_session = this; }
EmuSession::~EmuSession() {
    stop();
    if (g_session == this) g_session = nullptr;
}

bool EmuSession::create_hw_fb(unsigned w, unsigned h, std::string& error) {
    const retro_hw_render_callback& hw = core_.env.hw;
    if (!video.create_hw_framebuffer(w, h, hw.depth, hw.stencil, hw.bottom_left_origin, error)) return false;
    core_.env.hw_framebuffer = video.hw_framebuffer();
    hw_w_ = w;
    hw_h_ = h;
    return true;
}

// Abre la DLL y le da el entorno, sin llegar a retro_init: aquí el núcleo ya declara sus opciones.
bool EmuSession::open_core(const std::string& core_path, const std::map<std::string, std::string>& options,
                           std::string& error) {
    // Estado limpio para el núcleo nuevo, con las opciones guardadas por el usuario.
    void* (*loader)(const char*) = core_.env.proc_loader;
    core_.env = CoreEnvState{};
    core_.env.proc_loader = loader;
    core_.env.system_dir = system_dir.substr(0, system_dir.size() - 1);
    core_.env.save_dir = save_dir.substr(0, save_dir.size() - 1);
    core_.env.gl_major = video.gl_major();
    core_.env.gl_minor = video.gl_minor();
    core_.env.options = options;
    std::error_code ec;
    fs::create_directories(to_path(system_dir), ec);
    fs::create_directories(to_path(save_dir), ec);

    if (!core_.open(core_path, error)) return false;
    core_.api.set_environment(&Core::environment); // debe ir antes de retro_init
    core_.api.set_video_refresh(on_video_refresh);
    core_.api.set_audio_sample(on_audio_sample);
    core_.api.set_audio_sample_batch(on_audio_sample_batch);
    core_.api.set_input_poll(on_input_poll);
    core_.api.set_input_state(on_input_state);
    return true;
}

bool EmuSession::read_options(const std::string& core_path, const std::map<std::string, std::string>& saved,
                              OptionList& out, std::string& error) {
    if (active_ || !open_core(core_path, saved, error)) return false;
    out.order = core_.env.option_order;
    out.info = core_.env.option_info;
    out.values = core_.env.options;
    core_.close();
    return true;
}

bool EmuSession::open_installer(const std::string& core_path, const std::map<std::string, std::string>& options,
                                std::string& error) {
    if (active_ || !open_core(core_path, options, error)) return false;
    if (!core_.symbol("maxds_install_cia")) {
        error = I18n::tr("este núcleo no puede instalar archivos .cia");
        core_.close();
        return false;
    }
    core_.api.init();
    // Azahar elige su carpeta (saves/Azahar) al principio de retro_load_game. Con una ruta vacía hace
    // eso y falla al buscar el juego: justo lo que se necesita, sin arrancar nada.
    retro_game_info none{};
    none.path = "";
    if (core_.api.load_game(&none)) core_.api.unload_game();
    core_.env.message.clear();
    return true;
}

void EmuSession::close_installer() {
    if (active_ || !core_.api.deinit) return;
    core_.api.deinit();
    core_.close();
}

bool EmuSession::start(const std::string& core_path, const std::string& game_path, const std::string& console,
                       const std::map<std::string, std::string>& options, std::string& error) {
    stop();
    video.clear_frame();
    if (!open_core(core_path, options, error)) return false;
    core_.api.init();

    retro_system_info sys{};
    core_.api.get_system_info(&sys);
    core_name_ = sys.library_name ? sys.library_name : "?";
    std::printf("Núcleo: %s %s\n", core_name_.c_str(), sys.library_version ? sys.library_version : "");

    auto fail = [&](const std::string& msg) {
        error = msg;
        core_.api.deinit();
        core_.close();
        video.release_hw_framebuffer();
        rom_.clear();
        return false;
    };

    bool loaded = false;
    if (game_path.empty()) {
        if (!core_.env.support_no_game) return fail(I18n::tr("este núcleo necesita un juego"));
        loaded = core_.api.load_game(nullptr);
    } else {
        retro_game_info info{};
        info.path = game_path.c_str();
        if (!sys.need_fullpath) {
            std::ifstream f(to_path(game_path), std::ios::binary);
            if (!f) return fail(I18n::tr("no se pudo leer el archivo"));
            rom_.assign(std::istreambuf_iterator<char>(f), {});
            info.data = rom_.data();
            info.size = rom_.size();
        }
        loaded = core_.api.load_game(&info);
    }
    if (!loaded) return fail(I18n::tr("el núcleo no pudo cargar el juego (¿archivo dañado o cifrado?)"));

    // Resolución, fps y audio que pide el núcleo
    core_.api.get_system_av_info(&core_.env.av_info);
    core_.env.geometry_changed = false;
    const retro_system_av_info& av = core_.env.av_info;
    std::printf("Vídeo: %ux%u @ %.3f fps | Audio: %.0f Hz\n", av.geometry.base_width,
                av.geometry.base_height, av.timing.fps, av.timing.sample_rate);
    video.set_geometry(av.geometry);
    audio.init(av.timing.sample_rate);

    // Núcleo con GPU: framebuffer del tamaño de la imagen actual (crece si el núcleo la agranda).
    if (uses_vulkan()) {
        std::string vk_error;
        if (!vulkan_.init(static_cast<const retro_hw_render_context_negotiation_interface_vulkan*>(core_.env.vk_negotiation),
                          core_.env.proc_loader, vk_error)) {
            core_.api.unload_game();
            audio.shutdown();
            vulkan_.shutdown();
            return fail(I18n::tr("Vulkan: %1. Elige OpenGL en Ver → Motor gráfico (3DS).", vk_error));
        }
        core_.env.hw_interface = vulkan_.iface();
        if (core_.env.hw.context_reset) core_.env.hw.context_reset();
    } else if (core_.env.hw_requested) {
        unsigned w = av.geometry.base_width ? av.geometry.base_width : av.geometry.max_width;
        unsigned h = av.geometry.base_height ? av.geometry.base_height : av.geometry.max_height;
        if (!create_hw_fb(w, h, error)) {
            core_.api.unload_game();
            audio.shutdown();
            return fail(error);
        }
        if (core_.env.hw.context_reset) core_.env.hw.context_reset();
    }

    active_ = true;
    game_path_ = game_path;
    console_ = console.empty() ? core_name_ : console;
    fps_ = av.timing.fps > 0 ? av.timing.fps : 60.0;
    sample_rate_ = av.timing.sample_rate > 0 ? av.timing.sample_rate : 48000.0;
    geometry_changed_ = true; // que la interfaz ajuste la ventana
    return true;
}

void EmuSession::stop() {
    recorder.stop(); // termina el vídeo si se estaba grabando
    if (!active_) return;
    if (core_.env.hw_requested && core_.env.hw.context_destroy) core_.env.hw.context_destroy();
    core_.api.unload_game();
    core_.api.deinit();
    core_.close();
    vulkan_.shutdown();
    video.release_hw_framebuffer();
    video.clear_frame();
    video.clear_overlay();
    audio.shutdown();
    input.release_all();
    active_ = false;
    rom_.clear();
    game_path_.clear();
    hw_w_ = hw_h_ = 0;
}

void EmuSession::run_frame() {
    if (!active_) return;
    recorder.count_frame();
    if (core_.env.geometry_changed) {
        const retro_game_geometry& g = core_.env.av_info.geometry;
        video.set_geometry(g);
        core_.env.geometry_changed = false;
        geometry_changed_ = true;
        // Si la imagen ya no cabe en el framebuffer de la GPU, se agranda.
        if (core_.env.hw_requested && !uses_vulkan() && (g.base_width > hw_w_ || g.base_height > hw_h_)) {
            std::string error;
            if (!create_hw_fb(std::max(g.base_width, hw_w_), std::max(g.base_height, hw_h_), error))
                std::fprintf(stderr, "Error: %s\n", error.c_str());
        }
    }
    core_.api.run();
}

void EmuSession::reset() {
    if (active_) core_.api.reset();
}

bool EmuSession::take_geometry_changed() {
    bool changed = geometry_changed_ || core_.env.geometry_changed;
    geometry_changed_ = false;
    return changed;
}

std::string EmuSession::game_title() const {
    if (game_path_.empty()) return core_name_;
    std::string t = game_stem(game_path_);
    std::replace(t.begin(), t.end(), '_', ' ');
    while (!t.empty() && (t.back() == '-' || t.back() == ' ')) t.pop_back();
    return t;
}

std::string EmuSession::option(const std::string& key) const {
    auto it = core_.env.options.find(key);
    return it == core_.env.options.end() ? "" : it->second;
}

void EmuSession::set_option(const std::string& key, const std::string& value) {
    core_.env.options[key] = value;
    core_.env.options_updated = true; // el núcleo lo lee en su siguiente fotograma
}

// ---------------------------------------------------------------- Estados guardados

std::string EmuSession::state_path(int slot) const {
    return states_dir + game_stem(game_path_) + ".estado" + std::to_string(slot);
}

std::string EmuSession::state_time(int slot) const {
    if (!active_) return "";
    std::error_code ec;
    auto ftime = fs::last_write_time(to_path(state_path(slot)), ec);
    if (ec) return "";
    std::time_t t = std::chrono::system_clock::to_time_t(std::chrono::clock_cast<std::chrono::system_clock>(ftime));
    std::tm local{};
    localtime_s(&local, &t);
    char buf[32];
    std::strftime(buf, sizeof(buf), "%d/%m %H:%M", &local);
    return buf;
}

bool EmuSession::save_state(int slot, std::string& message) {
    if (!active_) return false;
    size_t size = core_.api.serialize_size();
    std::vector<unsigned char> data(size);
    if (size == 0 || !core_.api.serialize(data.data(), data.size())) {
        message = I18n::tr("No se pudo guardar el estado");
        return false;
    }
    std::string path = state_path(slot), tmp = path + ".tmp";
    std::error_code ec;
    fs::create_directories(to_path(states_dir), ec);
    {
        std::ofstream f(to_path(tmp), std::ios::binary | std::ios::trunc);
        f.write(reinterpret_cast<const char*>(data.data()), std::streamsize(data.size()));
        if (!f) { message = I18n::tr("No se pudo escribir el archivo del estado"); return false; }
    }
    fs::rename(to_path(tmp), to_path(path), ec); // nunca dejar un estado a medias
    if (ec) { message = I18n::tr("No se pudo escribir el archivo del estado"); return false; }
    message = I18n::tr("Estado guardado en la ranura %1", std::to_string(slot));
    return true;
}

bool EmuSession::load_state(int slot, std::string& message) {
    if (!active_) return false;
    std::ifstream f(to_path(state_path(slot)), std::ios::binary);
    if (!f) {
        message = I18n::tr("La ranura %1 está vacía", std::to_string(slot));
        return false;
    }
    std::vector<unsigned char> data(std::istreambuf_iterator<char>(f), {});
    if (data.empty() || !core_.api.unserialize(data.data(), data.size())) {
        message = I18n::tr("No se pudo cargar el estado de la ranura %1", std::to_string(slot));
        return false;
    }
    audio.clear();
    message = I18n::tr("Estado cargado de la ranura %1", std::to_string(slot));
    return true;
}

bool EmuSession::snapshot(std::vector<unsigned char>& out) {
    if (!active_) return false;
    size_t size = core_.api.serialize_size();
    if (size == 0) return false;
    out.resize(size);
    return core_.api.serialize(out.data(), out.size());
}

bool EmuSession::restore(const std::vector<unsigned char>& data) {
    if (!active_ || data.empty()) return false;
    return core_.api.unserialize(data.data(), data.size());
}

void EmuSession::set_cheats(const std::vector<Cheat>& cheats) {
    if (!active_ || !core_.api.cheat_set) return;
    if (core_.api.cheat_reset) core_.api.cheat_reset();
    unsigned index = 0;
    for (const Cheat& c : cheats)
        if (c.enabled) core_.api.cheat_set(index++, true, c.code.c_str());
}

// ==================================================================== Extras de Azahar

int EmuSession::install_cia(const std::string& path) {
    auto fn = reinterpret_cast<int (*)(const char*)>(core_.symbol("maxds_install_cia"));
    return fn ? fn(path.c_str()) : -1;
}

bool EmuSession::load_amiibo(const std::string& path) {
    auto fn = reinterpret_cast<bool (*)(const char*)>(core_.symbol("maxds_load_amiibo"));
    return fn && fn(path.c_str());
}

void EmuSession::remove_amiibo() {
    auto fn = reinterpret_cast<void (*)()>(core_.symbol("maxds_remove_amiibo"));
    if (fn) fn();
}

bool EmuSession::room_host(const std::string& nick, const std::string& name, int port, const std::string& password,
                           int slots) {
    auto fn = reinterpret_cast<bool (*)(const char*, const char*, int, const char*, int)>(core_.symbol("maxds_room_host"));
    return fn && fn(nick.c_str(), name.c_str(), port, password.c_str(), slots);
}

bool EmuSession::room_join(const std::string& nick, const std::string& address, int port, const std::string& password) {
    auto fn = reinterpret_cast<bool (*)(const char*, const char*, int, const char*)>(core_.symbol("maxds_room_join"));
    return fn && fn(nick.c_str(), address.c_str(), port, password.c_str());
}

void EmuSession::room_leave() {
    if (auto fn = reinterpret_cast<void (*)()>(core_.symbol("maxds_room_leave"))) fn();
}

void EmuSession::room_say(const std::string& message) {
    if (auto fn = reinterpret_cast<void (*)(const char*)>(core_.symbol("maxds_room_say"))) fn(message.c_str());
}

std::string EmuSession::lan_poll() {
    auto fn = active_ ? reinterpret_cast<int (*)(char*, int)>(core_.symbol("maxds_lan_poll")) : nullptr;
    char buffer[1024];
    const int size = fn ? fn(buffer, sizeof buffer) : 0;
    return size > 0 ? std::string(buffer, size_t(size)) : std::string();
}

void EmuSession::lan_leave() {
    if (auto fn = active_ ? reinterpret_cast<void (*)()>(core_.symbol("maxds_lan_leave")) : nullptr) fn();
}

std::string EmuSession::room_poll() {
    auto fn = reinterpret_cast<int (*)(char*, int)>(core_.symbol("maxds_room_poll"));
    if (!fn) return {};
    char buffer[16384];
    const int size = fn(buffer, sizeof buffer);
    return size > 0 ? std::string(buffer, size_t(size)) : std::string();
}
