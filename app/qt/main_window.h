// Ventana principal: barra de menús, biblioteca de juegos y la superficie del juego.
#pragma once

#include <QActionGroup>
#include <QDateTime>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QHash>
#include <QImage>
#include <QMainWindow>
#include <QSettings>
#include <QTimer>
#include <functional>
#include <map>
#include <vector>

#include "app_config.h"
#include "config_dialog.h"
#include "emu_session.h"
#include "library.h"
#include "rewind.h"

// Como QFileInfo::completeBaseName, pero distinto para cada juego instalado desde un .cia.
inline QString game_file_stem(const QString& path) {
    return installed_id(path.toStdString()).empty() ? QFileInfo(path).completeBaseName() : QString::fromStdString(game_stem(path.toStdString()));
}

struct RomInfo;
class DiscordPresence;

class QLabel;
class QMenu;
class QStackedWidget;
class LibraryPage;
class RenderWindow;

// Opciones de la línea de comandos (también las del modo de pruebas).
struct LaunchOptions {
    QStringList games;            // juegos a abrir (varios: uno tras otro, solo en pruebas)
    QString forced_core;          // ruta de un núcleo concreto
    QString folder;               // carpeta de juegos
    QString screenshot;           // pruebas: captura al terminar cada juego
    QStringList test_options; // pruebas: "clave=valor" aplicadas a mitad de la partida
    QString test_lan;             // pruebas: jugar en DS por Wi-Fi: "crear" o la dirección de la partida
    QString test_room;            // pruebas: crear ("24872") o entrar ("127.0.0.1:24872") en una sala
    bool list_saves = false;      // pruebas: escribir dónde está la partida de cada juego de la biblioteca y salir
    QString properties_capture;   // pruebas: capturar cada pestaña de Propiedades del primer juego y salir
    QString config_capture;       // pruebas: capturar cada pestaña de Configuración y salir
    int filter = -1;              // pruebas: filtro de imagen (sin guardarlo)
    bool split = false;
    QString graphics_api;         // pruebas: motor gráfico de 3DS (sin guardarlo)
    QString gba;                  // pruebas: juego de GBA en la ranura (sin guardarlo)
    bool blow = false;            // pruebas: soplar al micrófono todo el rato
    QString test_cia, test_amiibo; // pruebas: instalar / poner a mitad de partida
    bool test_stop = false;       // pruebas: "Detener y volver al menú" a mitad de partida
    bool test_backup = false;     // pruebas: copia de la partida a mitad de partida
    bool couch = false;           // pruebas: modo sofá (sin guardarlo)
    QString dns;                       // --dns IP: internet de DS con ese servidor, sin guardarlo (pruebas)
    double test_fast = -1;             // --avance N: avance rápido a esa velocidad (0 = sin límite), sin guardarla
    bool test_menu = false;       // pruebas: abrir el menú del juego a mitad de partida
    bool test_stick = false;      // pruebas: stick derecho hacia abajo a la derecha
    bool test_shot = false;       // pruebas: captura de pantalla (F12) a mitad de partida
    bool test_record = false;     // pruebas: grabar vídeo desde el principio hasta el final
    bool test_update = false;     // pruebas: buscar, descargar e instalar una actualización sin preguntar
    QString fake_version;         // pruebas: hacer como si esta fuera otra versión
    int player = 1;               // multijugador local de DS: número de esta ventana (1..4)
    long frames = -1;             // pruebas: fotogramas por juego
    long save_at = -1, load_at = -1;
    long press_b_at = -1;         // pruebas: pulsar B (tecla Z) en el fotograma N
    long rewind_at = -1;          // pruebas: rebobinar en el fotograma N...
    int rewind_ticks = 60;        // ...durante tantos fotogramas
};

enum class GameAction;

class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    MainWindow(const LaunchOptions& options, QWidget* parent = nullptr);
    ~MainWindow() override;

    bool init(QString& error);   // tras show(): crea el contexto OpenGL
    EmuSession& session() { return session_; }

    // Llamadas desde la superficie del juego.
    void handle_key(QKeyEvent* e, bool down);
    void render_requested();

protected:
    void closeEvent(QCloseEvent* e) override;
    void dragEnterEvent(QDragEnterEvent* e) override;
    void dropEvent(QDropEvent* e) override;
    void keyPressEvent(QKeyEvent* e) override;

private:
    // Construcción
    void build_library_page();
    void build_menus();
    QAction* add_action(QMenu* menu, const QString& text, const QKeySequence& key, void (MainWindow::*slot)());

    // Biblioteca y juegos
    void refresh_library();
    void reload_library(); // a petición del usuario: dice qué ha cambiado
    void choose_folder();
    void open_game_dialog();
    bool launch(const QString& path);
    void back_to_library();
    void update_recent_menu();
    void add_recent(const QString& path);
    void set_cover(const QString& game);
    void remove_cover(const QString& game);
    QString covers_dir() const;
    QString cover_path(const QString& game) const;
    // Portadas automáticas (GameTDB): main_window_covers.cpp
    void queue_auto_covers(const QList<QString>& games);
    void next_auto_cover();
    bool auto_covers_enabled() const;
    QStringList cover_queue_;
    // Multijugador local de DS (main_window_multi.cpp)
    void open_player_window();
    QString choose_ds_game(const QString& title);
    // DS por Wi-Fi con móviles u otros PC (main_window_multi.cpp)
    void open_lan();
    void start_lan_watch();       // tras abrir el juego: ¿se pudo entrar?
    void poll_lan();
    QString lan_request_;         // lo que se le pide al núcleo la próxima vez que abra un juego
    bool lan_on_ = false;
    QStringList lan_players_;     // los demás
    QTimer lan_timer_;
    QAction* act_lan_leave_ = nullptr;
    void claim_player_number();
    QString player_prefix() const; // "Jugador 2 · " en las ventanas de los demás jugadores
    void* player_mutex_ = nullptr;
    DiscordPresence* discord_ = nullptr;
    bool cover_busy_ = false;
    int covers_downloaded_ = 0;
    static QString game_key(const QString& path);
    QString display_title(const QString& path);

    // Icono y nombre leídos del juego (se guardan mientras el archivo no cambie).
    struct RomCache {
        bool loaded = false;
        qint64 size = 0;
        QDateTime modified;
        QString title, subtitle, publisher;
        QImage icon;
        quint64 title_id = 0; // solo 3DS
        QString code;    // código del juego, para la portada automática
        int version = -1, version_major = -1; // las de RomInfo
    };
    const RomCache& rom_data(const QString& path);
    struct GameVersions { QString game, update, dlc, summary; }; // summary: para la biblioteca, en corto
    GameVersions game_versions(const QString& path, bool ds);
    QString library_save(const QString& path); // partida de un juego sin abrirlo ("" si todavía no tiene)
    // Juegos comprimidos (main_window_archive.cpp)
    int core_index(const QString& path);                  // también mira dentro de .zip/.7z/.rar
    QString prepare_archive(const QString& archive, QString& error); // ruta del juego ya descomprimido
    void read_archive_info(const QString& archive, RomInfo& info);

    // Tiempo jugado
    void start_play_time(const QString& path);
    void pause_play_time(bool paused);
    void flush_play_time();
    // Bucle de emulación
    void tick();
    void schedule_next_frame();
    void library_tick();

    // Acciones de los menús
    void toggle_pause();
    void reset_game();
    void save_state();
    void load_state();
    void select_slot(int slot);
    void toggle_fullscreen();
    void set_window_scale(int scale);
    void set_layout(int layout);
    void toggle_swap();
    void set_resolution(int factor);
    void set_filter(int filter);
    void take_rewind_snapshot();
    void open_cheats();
    void set_split(bool on);
    void apply_split();
    void apply_cheats();
    QString cheats_path(const QString& game) const;
    void open_core_options();
    // Ventana con las opciones de un núcleo; cambia `options.values`. Con `reset` añade el botón
    // "Usar los ajustes generales" (lo pone a true si se pulsa). false = cancelado.
    bool edit_options(const QString& title, const QString& note, EmuSession::OptionList& options, bool* reset = nullptr);
    void open_config(ConfigDialog::Page page);
    void apply_config();
    bool process_pad_hotkeys(); // false si el atajo cerró el juego
    void show_controls_help();
    void show_about();

    // Extras (main_window_extras.cpp): micrófono, ranura GBA, .cia, amiibo, 3D, texturas,
    // ajustes por juego y partidas.
    void build_file_extras(QMenu* file, QAction* before);
    void build_system_extras(QMenu* system);
    void build_view_extras(QMenu* view);
    void sync_extra_menus();
    void add_launch_extras(const std::string& core_name, std::map<std::string, std::string>& options);
    void after_launch_extras();
    static QString per_game_group(const QString& game); // grupo de ajustes de un juego
    QString per_game_group() const { return per_game_group(current_game_); }
    bool per_game_active(const QString& game) const;
    bool per_game_active() const { return per_game_active(current_game_); }
    void set_per_game(bool on);
    std::map<std::string, std::string> effective_options(const std::string& core_name, const QString& game);
    bool reopen_game(const QString& why);      // pregunta y vuelve a abrir el juego
    void choose_gba_cart();
    // Internet de DS (servidores de fans que sustituyen a Nintendo WFC)
    void build_online_menu(QMenu* parent);
    void build_multiplayer_menu(QMenu* menu);
    void set_online_server(const QString& dns);
    void sync_online_menu();
    // Salas de 3DS
    void open_rooms(int page); // RoomsDialog::Page
    void poll_room();
    bool in_room() const { return room_state_ != 0 || lan_on_; } // conectado con otros
    class RoomsDialog* rooms_ = nullptr;
    QTimer room_timer_;
    int room_state_ = 0; // RoomStatus::State
    QAction *act_room_create_ = nullptr, *act_room_join_ = nullptr, *act_room_browse_ = nullptr, *act_room_show_ = nullptr, *act_room_leave_ = nullptr;
    void sync_room_menu();
    void install_cia();
    QStringList choose_cia_files();
    int install_cia_files(const QStringList& files, QStringList& report); // cuántos se instalaron
    QStringList installed_games_;              // de la última instalación: números de los juegos (no actualizaciones ni DLC)
    int installed_extras_ = 0;                 // y cuántas actualizaciones o DLC
    void run_game_action(const QString& path, GameAction action);
    // Desde la biblioteca, sin abrir el juego:
    void edit_game_settings(const QString& path, const CoreInfo& core);
    void edit_game_properties(const QString& path, const CoreInfo& core);
    void edit_game_cheats(const QString& path, const CoreInfo& core);
    void install_cia_from_library(const QString& path, const CoreInfo& core, QStringList files = {}); // path vacío = desde el menú Sistema
    void uninstall_game(const QString& path);
    void create_shortcut(const QString& game);
    void insert_amiibo();
    void set_stereo(const QString& mode);
    void set_stereo_depth(int depth);
    void set_custom_textures(bool on);
    void open_textures_folder();
    QString textures_folder() const;
    // Partidas
    QString backups_dir() const;               // respaldos/<juego>/
    QString save_location() const;             // .sav (DS) o carpeta de la partida (3DS)
    bool make_backup(bool automatic, QString& error);
    void backup_now();
    void restore_backup();
    void import_save();
    void export_save();
    void open_saves_folder();
    QString current_game_;                     // juego que se está abriendo o jugando
    QMenu *mic_menu_ = nullptr, *stereo_menu_ = nullptr, *amiibo_menu_ = nullptr, *saves_menu_ = nullptr;
    QActionGroup *mic_group_ = nullptr, *stereo_group_ = nullptr, *depth_group_ = nullptr;
    QAction *act_per_game_ = nullptr, *act_gba_ = nullptr, *act_cia_ = nullptr, *act_textures_ = nullptr;
    QAction *act_textures_dir_ = nullptr, *act_import_save_ = nullptr, *act_export_save_ = nullptr;
    QMenu* depth_menu_ = nullptr;

    // Modo sofá y menú del juego con el mando (main_window_couch.cpp)
    struct CouchItem {
        QString label;
        std::function<void()> activate;   // A / Intro
        std::function<void(int)> adjust;  // ◀ ▶
    };
    void set_couch_mode(bool on, bool save = true);
    void open_couch_menu();
    void close_couch_menu();
    std::vector<CouchItem> couch_menu_items();
    void couch_menu_input(bool up, bool down, bool left, bool right, bool accept, bool back);
    bool couch_menu_key(QKeyEvent* e, bool down);
    void draw_couch_menu();
    bool couch_ = false, menu_open_ = false, menu_was_paused_ = false;
    int menu_index_ = 0, test_menu_ticks_ = 0;
    QAction* act_couch_ = nullptr;

    // Actualizaciones desde GitHub (main_window_update.cpp)
    QString running_version() const;
    void build_update_menu(QMenu* help);
    void build_language_menu(QMenu* config);
    void startup_update_check();
    void check_for_updates(bool manual);
    void offer_update(const QString& tag, const QString& title, const QString& notes, const QString& url, qint64 size);
    void download_update(const QString& tag, const QString& url, qint64 size);
    void install_update(const QString& tag, const QString& zip_path);
    class QNetworkAccessManager* net_ = nullptr;

    // Capturas y vídeo (main_window_media.cpp)
    QString media_path(const QString& suffix) const;
    void take_screenshot();
    void toggle_recording();
    void stop_recording();
    void record_frame();
    void sync_media_menu();
    void build_media_menu(QMenu* menu);
    QAction* act_screenshot_ = nullptr;
    QAction* act_record_ = nullptr;
    QString recording_path_;

    void update_actions();
    void sync_view_menu();
    void fit_window(int scale);
    void show_message(const QString& text, int ms = 2500);
    void refresh_message();
    std::map<std::string, std::string> saved_options(const std::string& core_name);
    void store_option(const std::string& key, const std::string& value);
    QString games_folder() const;

    LaunchOptions opts_;
    QSettings settings_;
    AppConfig config_;
    QString base_dir_;
    EmuSession session_;
    std::vector<CoreInfo> cores_;
    std::vector<GameEntry> games_;

    QStackedWidget* stack_ = nullptr;
    LibraryPage* library_page_ = nullptr;
    QHash<QString, RomCache> rom_cache_;
    bool first_refresh_ = true;
    QString playing_title_;
    QString play_path_;
    qint64 play_ms_ = 0;
    QElapsedTimer play_clock_;
    QWidget* render_container_ = nullptr;
    RenderWindow* render_ = nullptr;

    // Menús y acciones que cambian de estado
    QList<QAction*> shortcut_actions_;
    QMenu* recent_menu_ = nullptr;
    QMenu* save_menu_ = nullptr;
    QMenu* load_menu_ = nullptr;
    QAction *act_close_ = nullptr, *act_reload_ = nullptr, *act_pause_ = nullptr, *act_reset_ = nullptr, *act_stop_ = nullptr, *act_fast_ = nullptr;
    QAction *act_save_ = nullptr, *act_load_ = nullptr, *act_fullscreen_ = nullptr, *act_swap_ = nullptr;
    QAction *act_core_options_ = nullptr;
    QActionGroup* filter_group_ = nullptr;
    QActionGroup* slot_group_ = nullptr;
    QActionGroup* layout_group_ = nullptr;
    QActionGroup* resolution_group_ = nullptr;
    QList<QAction*> layout_actions_, resolution_actions_, scale_actions_;
    QMenu* resolution_menu_ = nullptr;
    int current_res_factor() const;
    int ds_res_at_launch_ = 1;       // resolución de DS con la que se abrió el juego

    // Bucle
    QTimer frame_timer_, library_timer_, message_timer_;
    QElapsedTimer clock_;
    qint64 next_frame_ns_ = 0;
    bool paused_ = false, fast_forward_ = false, fast_hold_ = false, fast_pad_ = false;
    QActionGroup* online_group_ = nullptr;
    double fast_speed_ = 0; // cuántas veces más rápido va el avance rápido (0 = sin límite)
    // Rebobinar
    Rewind rewind_;
    QAction* act_rewind_ = nullptr;
    QAction* act_cheats_ = nullptr;
    QAction* act_split_ = nullptr;
    QMenu* api_menu_ = nullptr;
    QActionGroup* api_group_ = nullptr;
    bool split_ = false;                       // pantalla inferior en otra ventana
    class BottomScreenWindow* bottom_ = nullptr;
    bool rewind_key_ = false, rewind_pad_ = false, was_rewinding_ = false, rewind_empty_shown_ = false;
    int rewind_snapshots_ = 0;
    bool rewind_unavailable_ = false; // el núcleo tarda demasiado en guardar estados
    qint64 rewind_cost_us_ = 0;
    int rewind_interval_ = 4, frames_since_snapshot_ = 0, test_rewind_left_ = 0;
    bool hotkey_prev_[HkCount] = {};
    int slot_ = 1;
    int fps_count_ = 0;
    qint64 fps_timer_ns_ = 0;
    QString message_;

    // Modo de pruebas
    long test_frame_ = 0;
    int test_index_ = 0;
};
