// Carga un núcleo libretro (DLL) y atiende sus peticiones de "entorno".
#pragma once

#include <map>
#include <string>
#include <vector>
#include "libretro.h"

// Punteros a las funciones retro_* que exporta el núcleo.
struct CoreApi {
    void (*init)(void);
    void (*deinit)(void);
    unsigned (*api_version)(void);
    void (*get_system_info)(retro_system_info*);
    void (*get_system_av_info)(retro_system_av_info*);
    void (*set_environment)(retro_environment_t);
    void (*set_video_refresh)(retro_video_refresh_t);
    void (*set_audio_sample)(retro_audio_sample_t);
    void (*set_audio_sample_batch)(retro_audio_sample_batch_t);
    void (*set_input_poll)(retro_input_poll_t);
    void (*set_input_state)(retro_input_state_t);
    void (*set_controller_port_device)(unsigned, unsigned);
    void (*reset)(void);
    void (*run)(void);
    size_t (*serialize_size)(void);
    bool (*serialize)(void*, size_t);
    bool (*unserialize)(const void*, size_t);
    bool (*load_game)(const retro_game_info*);
    void (*unload_game)(void);
    void (*cheat_reset)(void) = nullptr;               // opcionales
    void (*cheat_set)(unsigned, bool, const char*) = nullptr;
};

// Una opción del núcleo: descripción y valores posibles (el primero es el de por defecto).
struct CoreOption {
    std::string description;
    std::vector<std::string> values;
};

// Lo que el núcleo nos ha comunicado a través del entorno.
struct CoreEnvState {
    retro_pixel_format pixel_format = RETRO_PIXEL_FORMAT_0RGB1555; // valor por defecto de libretro
    bool support_no_game = false;
    bool geometry_changed = false;  // el núcleo cambió resolución/aspecto
    retro_system_av_info av_info{};
    std::string system_dir;
    std::string save_dir;

    // Renderizado por GPU
    bool hw_requested = false;           // el núcleo pidió SET_HW_RENDER y lo aceptamos
    retro_hw_render_callback hw{};       // copia de lo que pidió (incluye context_reset/destroy)
    uintptr_t hw_framebuffer = 0;        // FBO donde debe dibujar (lo rellena el programa)
    int gl_major = 0, gl_minor = 0;      // versión del contexto que tenemos
    bool prefer_vulkan = false;          // qué API gráfica sugerimos al núcleo (GET_PREFERRED_HW_RENDER)
    const void* vk_negotiation = nullptr; // interfaz de negociación de Vulkan que dio el núcleo
    const void* hw_interface = nullptr;   // lo que devolvemos en GET_HW_RENDER_INTERFACE
    std::string message; // último aviso del núcleo para el usuario (SET_MESSAGE)
    void* (*proc_loader)(const char*) = nullptr; // funciones OpenGL del contexto (lo pone la interfaz)

    bool shutdown_requested = false;     // el núcleo pidió cerrar (RETRO_ENVIRONMENT_SHUTDOWN)

    // Opciones del núcleo: valor actual (clave -> valor) y lo que declaró el núcleo.
    // Los valores guardados por el usuario se ponen en options antes de cargar el juego.
    std::map<std::string, std::string> options;
    std::map<std::string, CoreOption> option_info;
    std::vector<std::string> option_order;   // en el orden en que las declaró
    bool options_updated = false;

    bool verbose_log = false;            // mostrar mensajes DEBUG del núcleo
};

class Core {
public:
    ~Core();

    // Abre la DLL y resuelve todas las funciones. Devuelve false y rellena `error` si falla.
    bool open(const std::string& path, std::string& error);
    void close();

    CoreApi api{};
    CoreEnvState env;

    // Callback de entorno que se pasa al núcleo (usa la instancia activa).
    static bool environment(unsigned cmd, void* data);

    // Función exportada que no es de libretro (extras de larpDs+); nullptr si no está.
    void* symbol(const char* name) const;

private:
    void* handle_ = nullptr;
};
