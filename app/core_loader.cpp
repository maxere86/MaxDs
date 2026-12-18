#include "core_loader.h"
#include "microphone.h"
#include "motion.h"

#include <SDL.h>
#include <algorithm>
#include <cstdarg>
#include <cstdio>

namespace {

Core* g_active = nullptr; // libretro usa callbacks C sin contexto: guardamos la instancia aquí

void log_printf(retro_log_level level, const char* fmt, ...) {
    if (level == RETRO_LOG_DEBUG && !(g_active && g_active->env.verbose_log)) return;
    static const char* names[] = {"DEBUG", "INFO", "WARN", "ERROR"};
    const char* name = (level >= 0 && level <= 3) ? names[level] : "?";
    std::fprintf(stderr, "[nucleo %s] ", name);
    va_list args;
    va_start(args, fmt);
    std::vfprintf(stderr, fmt, args);
    va_end(args);
}

uintptr_t RETRO_CALLCONV hw_get_current_framebuffer() {
    return g_active ? g_active->env.hw_framebuffer : 0;
}

retro_proc_address_t RETRO_CALLCONV hw_get_proc_address(const char* sym) {
    if (!g_active || !g_active->env.proc_loader) return nullptr;
    return reinterpret_cast<retro_proc_address_t>(g_active->env.proc_loader(sym));
}

template <typename T>
bool resolve(void* handle, const char* name, T& out, std::string& error) {
    out = reinterpret_cast<T>(SDL_LoadFunction(handle, name));
    if (!out) {
        error = std::string("al núcleo le falta la función ") + name;
        return false;
    }
    return true;
}

} // namespace

Core::~Core() { close(); }

bool Core::open(const std::string& path, std::string& error) {
    close();
    handle_ = SDL_LoadObject(path.c_str());
    if (!handle_) {
        error = std::string("no se pudo abrir ") + path + ": " + SDL_GetError();
        return false;
    }

#define RESOLVE(field, sym) if (!resolve(handle_, sym, api.field, error)) { close(); return false; }
    RESOLVE(init, "retro_init")
    RESOLVE(deinit, "retro_deinit")
    RESOLVE(api_version, "retro_api_version")
    RESOLVE(get_system_info, "retro_get_system_info")
    RESOLVE(get_system_av_info, "retro_get_system_av_info")
    RESOLVE(set_environment, "retro_set_environment")
    RESOLVE(set_video_refresh, "retro_set_video_refresh")
    RESOLVE(set_audio_sample, "retro_set_audio_sample")
    RESOLVE(set_audio_sample_batch, "retro_set_audio_sample_batch")
    RESOLVE(set_input_poll, "retro_set_input_poll")
    RESOLVE(set_input_state, "retro_set_input_state")
    RESOLVE(set_controller_port_device, "retro_set_controller_port_device")
    RESOLVE(reset, "retro_reset")
    RESOLVE(run, "retro_run")
    RESOLVE(serialize_size, "retro_serialize_size")
    RESOLVE(serialize, "retro_serialize")
    RESOLVE(unserialize, "retro_unserialize")
    RESOLVE(load_game, "retro_load_game")
    RESOLVE(unload_game, "retro_unload_game")
#undef RESOLVE
    api.cheat_reset = reinterpret_cast<decltype(api.cheat_reset)>(SDL_LoadFunction(handle_, "retro_cheat_reset"));
    api.cheat_set = reinterpret_cast<decltype(api.cheat_set)>(SDL_LoadFunction(handle_, "retro_cheat_set"));

    if (api.api_version() != RETRO_API_VERSION) {
        error = "versión de API libretro incompatible";
        close();
        return false;
    }
    g_active = this;
    return true;
}

void* Core::symbol(const char* name) const {
    return handle_ ? SDL_LoadFunction(handle_, name) : nullptr;
}

void Core::close() {
    if (handle_) {
        SDL_UnloadObject(handle_);
        handle_ = nullptr;
    }
    api = {};
    if (g_active == this) g_active = nullptr;
}

bool Core::environment(unsigned cmd, void* data) {
    Core* self = g_active;
    if (!self) return false;
    CoreEnvState& env = self->env;

    switch (cmd) {
    case RETRO_ENVIRONMENT_GET_SENSOR_INTERFACE:
        if (!data) return false;
        *static_cast<retro_sensor_interface*>(data) = *Motion::iface();
        return true;
    case RETRO_ENVIRONMENT_GET_MICROPHONE_INTERFACE: {
        auto* mic = static_cast<retro_microphone_interface*>(data);
        if (!mic || mic->interface_version != RETRO_MICROPHONE_INTERFACE_VERSION) return false;
        *mic = *Microphone::iface();
        return true;
    }
    case RETRO_ENVIRONMENT_GET_CAN_DUPE:
        *static_cast<bool*>(data) = true;
        return true;

    case RETRO_ENVIRONMENT_SET_PIXEL_FORMAT: {
        auto fmt = *static_cast<const retro_pixel_format*>(data);
        if (fmt != RETRO_PIXEL_FORMAT_0RGB1555 && fmt != RETRO_PIXEL_FORMAT_XRGB8888 &&
            fmt != RETRO_PIXEL_FORMAT_RGB565)
            return false;
        env.pixel_format = fmt;
        return true;
    }

    case RETRO_ENVIRONMENT_GET_SYSTEM_DIRECTORY:
        *static_cast<const char**>(data) = env.system_dir.c_str();
        return true;

    case RETRO_ENVIRONMENT_GET_SAVE_DIRECTORY:
        *static_cast<const char**>(data) = env.save_dir.c_str();
        return true;

    case RETRO_ENVIRONMENT_GET_LOG_INTERFACE:
        static_cast<retro_log_callback*>(data)->log = log_printf;
        return true;

    case RETRO_ENVIRONMENT_SET_SUPPORT_NO_GAME:
        env.support_no_game = *static_cast<const bool*>(data);
        return true;

    case RETRO_ENVIRONMENT_SET_GEOMETRY:
        env.av_info.geometry = *static_cast<const retro_game_geometry*>(data);
        env.geometry_changed = true;
        return true;

    case RETRO_ENVIRONMENT_SET_SYSTEM_AV_INFO:
        env.av_info = *static_cast<const retro_system_av_info*>(data);
        env.geometry_changed = true;
        return true;

    // ---- Opciones del núcleo (formato clásico: "Descripción; valor1|valor2|...")
    case RETRO_ENVIRONMENT_SET_VARIABLES: {
        for (auto* v = static_cast<const retro_variable*>(data); v && v->key; ++v) {
            std::string desc = v->value ? v->value : "";
            size_t semi = desc.find("; ");
            std::string values = semi == std::string::npos ? "" : desc.substr(semi + 2);
            CoreOption info;
            info.description = semi == std::string::npos ? desc : desc.substr(0, semi);
            size_t start = 0;
            while (start <= values.size() && !values.empty()) {
                size_t bar = values.find('|', start);
                info.values.push_back(values.substr(start, bar == std::string::npos ? std::string::npos : bar - start));
                if (bar == std::string::npos) break;
                start = bar + 1;
            }
            std::string def = info.values.empty() ? "" : info.values.front(); // el primero es el valor por defecto
            // Un valor guardado que el núcleo ya no admite se descarta.
            auto it = env.options.find(v->key);
            if (it != env.options.end() && std::find(info.values.begin(), info.values.end(), it->second) == info.values.end())
                it->second = def;
            env.options.try_emplace(v->key, def);
            if (!env.option_info.count(v->key)) env.option_order.push_back(v->key);
            env.option_info[v->key] = std::move(info);
        }
        env.options_updated = true;
        return true;
    }

    case RETRO_ENVIRONMENT_GET_VARIABLE: {
        auto* var = static_cast<retro_variable*>(data);
        auto it = var && var->key ? env.options.find(var->key) : env.options.end();
        if (it == env.options.end()) {
            if (var) var->value = nullptr;
            return false;
        }
        var->value = it->second.c_str();
        return true;
    }

    case RETRO_ENVIRONMENT_GET_VARIABLE_UPDATE:
        *static_cast<bool*>(data) = env.options_updated;
        env.options_updated = false;
        return true;

    // Aceptadas pero todavía sin uso.
    case RETRO_ENVIRONMENT_SET_INPUT_DESCRIPTORS:
    case RETRO_ENVIRONMENT_SET_CONTROLLER_INFO:
    case RETRO_ENVIRONMENT_SET_PERFORMANCE_LEVEL:
    case RETRO_ENVIRONMENT_SET_MEMORY_MAPS:
    case RETRO_ENVIRONMENT_SET_SERIALIZATION_QUIRKS:
        return true;

    case RETRO_ENVIRONMENT_SET_MESSAGE: {
        const auto* msg = static_cast<const retro_message*>(data);
        if (msg && msg->msg) {
            std::fprintf(stderr, "[nucleo MENSAJE] %s\n", msg->msg);
            g_active->env.message = msg->msg;
        }
        return true;
    }

    case RETRO_ENVIRONMENT_SHUTDOWN:
        env.shutdown_requested = true;
        return true;

    case RETRO_ENVIRONMENT_GET_JIT_CAPABLE: // en PC se puede generar código en tiempo real
        *static_cast<bool*>(data) = true;
        return true;

    // ---- Renderizado por GPU (OpenGL)
    case RETRO_ENVIRONMENT_GET_PREFERRED_HW_RENDER:
        *static_cast<unsigned*>(data) = env.prefer_vulkan ? RETRO_HW_CONTEXT_VULKAN : RETRO_HW_CONTEXT_OPENGL_CORE;
        return true;

    case RETRO_ENVIRONMENT_SET_HW_RENDER: {
        auto* cb = static_cast<retro_hw_render_callback*>(data);
        if (cb->context_type == RETRO_HW_CONTEXT_VULKAN) {
            // El dispositivo se crea después de retro_load_game (ver EmuSession::start).
            env.hw = *cb;
            env.hw_requested = true;
            std::printf("El núcleo usará la GPU: Vulkan\n");
            return true;
        }
        bool gl_type = cb->context_type == RETRO_HW_CONTEXT_OPENGL ||
                       cb->context_type == RETRO_HW_CONTEXT_OPENGL_CORE;
        int want = int(cb->version_major) * 10 + int(cb->version_minor);
        int have = env.gl_major * 10 + env.gl_minor;
        if (!gl_type || want > have) {
            std::fprintf(stderr, "El núcleo pide un contexto GPU no soportado (tipo %d, versión %u.%u)\n",
                         int(cb->context_type), cb->version_major, cb->version_minor);
            return false;
        }
        cb->get_current_framebuffer = hw_get_current_framebuffer;
        cb->get_proc_address = hw_get_proc_address;
        env.hw = *cb;
        env.hw_requested = true;
        std::printf("El núcleo usará la GPU: OpenGL %u.%u%s\n", cb->version_major, cb->version_minor,
                    cb->context_type == RETRO_HW_CONTEXT_OPENGL_CORE ? " core" : "");
        return true;
    }

    case RETRO_ENVIRONMENT_GET_HW_RENDER_CONTEXT_NEGOTIATION_INTERFACE_SUPPORT: {
        auto* q = static_cast<retro_hw_render_context_negotiation_interface*>(data);
        if (!q) return false;
        q->interface_version = q->interface_type == RETRO_HW_RENDER_CONTEXT_NEGOTIATION_INTERFACE_VULKAN ? 1 : 0;
        return true;
    }

    case RETRO_ENVIRONMENT_SET_HW_RENDER_CONTEXT_NEGOTIATION_INTERFACE: {
        auto* n = static_cast<const retro_hw_render_context_negotiation_interface*>(data);
        if (!n || n->interface_type != RETRO_HW_RENDER_CONTEXT_NEGOTIATION_INTERFACE_VULKAN) return false;
        env.vk_negotiation = n;
        return true;
    }

    case RETRO_ENVIRONMENT_GET_HW_RENDER_INTERFACE:
        if (!env.hw_interface || !data) return false;
        *static_cast<const void**>(data) = env.hw_interface;
        return true;

    case RETRO_ENVIRONMENT_SET_HW_SHARED_CONTEXT: // usamos un único contexto en un único hilo
        return true;

    case RETRO_ENVIRONMENT_GET_CORE_OPTIONS_VERSION:
        *static_cast<unsigned*>(data) = 0; // solo opciones "clásicas" por ahora
        return true;

    default:
        return false;
    }
}
