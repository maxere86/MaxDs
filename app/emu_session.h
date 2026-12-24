// Sesión de juego: abre un núcleo libretro, carga el juego, ejecuta fotogramas, estados
// guardados y opciones. No sabe nada de la interfaz: la ventana (Qt) le da un contexto
// OpenGL activo y le pide fotogramas.
#pragma once

#include <map>
#include <string>

#include "audio.h"
#include "core_loader.h"
#include "input.h"
#include "recorder.h"
#include "video.h"
#include "vulkan_bridge.h"

class EmuSession {
public:
    EmuSession();
    ~EmuSession();

    Video video;
    Audio audio;
    Input input;
    Recorder recorder;

    // Carpetas (con barra final): system/, saves/, states/.
    std::string system_dir, save_dir, states_dir;

    // Con el contexto OpenGL activo. `options` = valores guardados por el usuario para este núcleo.
    // Funciones OpenGL del contexto de la ventana: los núcleos con GPU las piden al programa.
    void set_gl_loader(void* (*loader)(const char*)) { core_.env.proc_loader = loader; }
    bool start(const std::string& core_path, const std::string& game_path, const std::string& console,
               const std::map<std::string, std::string>& options, std::string& error);
    void stop();
    bool active() const { return active_; }

    // Sin abrir ningún juego (desde la biblioteca):
    // Pregunta al núcleo qué opciones tiene. `values` son los valores guardados (o los de por defecto).
    struct OptionList {
        std::vector<std::string> order;
        std::map<std::string, CoreOption> info;
        std::map<std::string, std::string> values;
    };
    bool read_options(const std::string& core_path, const std::map<std::string, std::string>& saved,
                      OptionList& out, std::string& error);
    // Prepara el núcleo de 3DS solo para install_cia(); al terminar hay que llamar a close_installer().
    bool open_installer(const std::string& core_path, const std::map<std::string, std::string>& options,
                        std::string& error);
    void close_installer();

    // Ejecuta un fotograma (contexto OpenGL activo). No dibuja en la ventana.
    void run_frame();
    void reset();

    // true una vez cada vez que el núcleo cambió de resolución o pidió cerrar.
    bool take_geometry_changed();
    bool shutdown_requested() const { return core_.env.shutdown_requested; }
    std::string take_core_message() { std::string m; m.swap(core_.env.message); return m; }

    // Estados guardados (ranuras 0-9). `message` explica el resultado para mostrarlo.
    bool save_state(int slot, std::string& message);
    bool load_state(int slot, std::string& message);
    std::string state_time(int slot) const;   // "" si la ranura está vacía

    // Trucos: (activado, código "XXXXXXXX YYYYYYYY+..."). Sustituye a los anteriores.
    struct Cheat { bool enabled; std::string code; };
    void set_cheats(const std::vector<Cheat>& cheats);
    bool supports_cheats() const { return core_.api.cheat_set != nullptr; }

    // Extras de Azahar (3DS). Solo con un juego abierto.
    bool supports_cia() const { return active_ && core_.symbol("maxds_install_cia"); }
    bool supports_amiibo() const { return active_ && core_.symbol("maxds_load_amiibo"); }
    // Instala un .cia (puede tardar: se puede llamar desde otro hilo con la emulación parada).
    // Devuelve el código de Azahar (0 = bien) o -1 si el núcleo no sabe hacerlo.
    int install_cia(const std::string& path);
    bool load_amiibo(const std::string& path);
    void remove_amiibo();

    // Salas de 3DS (inalámbrico local por red). Entrar no espera: el resultado llega con room_poll().
    bool supports_rooms() const { return active_ && core_.symbol("maxds_room_poll"); }
    bool room_host(const std::string& nick, const std::string& name, int port, const std::string& password, int slots);
    bool room_join(const std::string& nick, const std::string& address, int port, const std::string& password);
    void room_leave();
    void room_say(const std::string& message);
    // DS por Wi-Fi con móviles u otros PC (se pide con la opción "maxds_lan" al abrir el juego).
    std::string lan_poll(); // Lan::status de cores/melonds_libretro/lan_mp.h; vacío si el núcleo no lo tiene
    void lan_leave();
    std::string room_poll(); // estado, miembros y novedades (formato en maxds_extras.cpp)

    // Estado en memoria (para rebobinar).
    bool snapshot(std::vector<unsigned char>& out);
    bool restore(const std::vector<unsigned char>& data);

    // Opciones del núcleo en marcha.
    const CoreEnvState& env() const { return core_.env; }
    bool has_option(const std::string& key) const { return core_.env.option_info.count(key) != 0; }
    std::string option(const std::string& key) const;
    void set_option(const std::string& key, const std::string& value);

    const std::string& game_path() const { return game_path_; }
    const std::string& core_name() const { return core_name_; }
    const std::string& console() const { return console_; }
    std::string game_title() const;
    bool vulkan_active() const { return vulkan_.active(); }
    unsigned vulkan_copy(unsigned w, unsigned h, unsigned& tw, unsigned& th) { return vulkan_.copy_to_gl(w, h, tw, th); }
    double fps() const { return fps_; }
    double sample_rate() const { return sample_rate_; }

private:
    bool open_core(const std::string& core_path, const std::map<std::string, std::string>& options, std::string& error);
    bool create_hw_fb(unsigned w, unsigned h, std::string& error);
    std::string state_path(int slot) const;

    Core core_;
    VulkanBridge vulkan_;
    bool uses_vulkan() const { return core_.env.hw_requested && core_.env.hw.context_type == RETRO_HW_CONTEXT_VULKAN; }
    bool active_ = false;
    std::string game_path_, core_name_, console_;
    std::vector<unsigned char> rom_;
    unsigned hw_w_ = 0, hw_h_ = 0;
    double fps_ = 60.0;
    double sample_rate_ = 48000.0;
    bool geometry_changed_ = false;
};
