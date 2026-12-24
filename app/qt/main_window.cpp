#include "tr.h"
#include "archive.h"
#include "discord.h"
#include "main_window.h"
#include "maxds_version.h"
#include "rooms_dialog.h"

#include <QApplication>
#include <QCloseEvent>
#include <QComboBox>
#include <QCryptographicHash>
#include <QDesktopServices>
#include <QProcess>
#include <QSet>
#include <QUrl>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QDragEnterEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QMenuBar>
#include <QMessageBox>
#include <QMimeData>
#include <QPainter>
#include <QPushButton>
#include <QScreen>
#include <QSignalBlocker>
#include <QScrollArea>
#include <QStackedWidget>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

#include "libretro.h"
#include "library_page.h"
#include "cheats.h"
#include "render_window.h"
#include "rom_info.h"
#include "microphone.h"

namespace {

constexpr int kLibraryWidth = 1180, kLibraryHeight = 780;

// Disposición de pantallas: cada núcleo la llama a su manera.
// Orden: arriba y abajo, lado a lado, grande + pequeña, una sola.
struct LayoutKeys {
    const char* key;
    const char* values[4];
    const char* swap_key;
    const char* swap_values[2];   // normal, intercambiada
};
const LayoutKeys kLayouts[] = {
    {"citra_layout_option", {"default", "side_by_side", "large_screen", "single_screen"},
     "citra_swap_screen", {"Top", "Bottom"}},
    {"melonds_layout", {"vertical", "horizontal", "grande", "una"}, "melonds_swap", {"no", "si"}},
};
const char* kLayoutNames[4] = {N("Arriba y abajo"), N("Lado a lado"), N("Pantalla grande y pequeña"), N("Solo una pantalla")};
// Resolución interna: la opción del núcleo que la tenga (3DS: Azahar; DS: la nuestra de melonDS).
const char* res_key(const EmuSession& s) {
    return s.has_option("melonds_resolucion") ? "melonds_resolucion" : "citra_resolution_factor";
}
const char* kApiKey = "citra_graphics_api"; // Auto | Vulkan | OpenGL | Software

const LayoutKeys* layout_keys(const EmuSession& s) {
    if (!s.active()) return nullptr;
    for (const auto& l : kLayouts)
        if (s.has_option(l.key)) return &l;
    return nullptr;
}

QString numbered(const QString& path, int index, int total) {
    if (total <= 1) return path;
    QFileInfo fi(path);
    return fi.dir().filePath(fi.completeBaseName() + "_" + QString::number(index + 1) + "." + fi.suffix());
}

} // namespace

// ==================================================================== Construcción

MainWindow::MainWindow(const LaunchOptions& options, QWidget* parent)
    : QMainWindow(parent),
      opts_(options),
      settings_(QCoreApplication::applicationDirPath() + "/MaxDs.ini", QSettings::IniFormat) {
    base_dir_ = QDir::toNativeSeparators(QCoreApplication::applicationDirPath() + "/");
    session_.input.init();
    if (!opts_.folder.isEmpty()) settings_.setValue("carpeta_juegos", QFileInfo(opts_.folder).absoluteFilePath());
    config_.load(settings_);
    apply_config();

    cores_ = discover_cores((base_dir_ + "cores").toStdString());
    for (const auto& c : cores_) std::printf("Núcleo disponible: %s (%s)\n", c.name.c_str(), c.console.c_str());

    setWindowTitle(QString("larpDs+"));
    setAcceptDrops(true);

    stack_ = new QStackedWidget(this);
    build_library_page();
    render_ = new RenderWindow(this);
    render_container_ = QWidget::createWindowContainer(render_, stack_);
    render_container_->setFocusPolicy(Qt::StrongFocus);
    render_container_->setMinimumSize(256, 192);
    stack_->addWidget(library_page_);
    stack_->addWidget(render_container_);
    setCentralWidget(stack_);
    discord_ = new DiscordPresence(this);
    discord_->set_enabled(settings_.value("discord/activo", true).toBool());
    build_menus();

    frame_timer_.setSingleShot(true);
    frame_timer_.setTimerType(Qt::PreciseTimer);
    connect(&frame_timer_, &QTimer::timeout, this, &MainWindow::tick);
    connect(&library_timer_, &QTimer::timeout, this, &MainWindow::library_tick);
    message_timer_.setSingleShot(true);
    connect(&message_timer_, &QTimer::timeout, this, [this] {
        message_.clear();
        refresh_message();
    });
    clock_.start();

    resize(kLibraryWidth, kLibraryHeight);
    refresh_library();
    update_actions();
}

MainWindow::~MainWindow() {
    frame_timer_.stop();
    if (render_ && render_->make_current()) {
        session_.stop();
        session_.video.shutdown();
    }
    session_.input.shutdown();
    delete render_container_; // destruye la superficie mientras la sesión sigue viva
    render_container_ = nullptr;
    render_ = nullptr;
}

bool MainWindow::init(QString& error) {
    // La superficie OpenGL necesita existir: se muestra un momento para crearla.
    stack_->setCurrentWidget(render_container_);
    render_->create();
    if (!render_->init_gl(error)) return false;
    stack_->setCurrentWidget(library_page_);

    if (!opts_.config_capture.isEmpty()) {
        QTimer::singleShot(300, this, [this] {
            auto* dialog = new ConfigDialog(config_, session_.input, base_dir_, this);
            dialog->show();
            for (int p = 0; p <= ConfigDialog::PageDs; ++p) {
                dialog->show_page(ConfigDialog::Page(p));
                QCoreApplication::processEvents();
                QString path = numbered(opts_.config_capture, p, 5);
                std::printf("Captura %s: %s\n", dialog->grab().save(path) ? "guardada" : "FALLÓ", path.toUtf8().constData());
            }
            dialog->close();
            close();
        });
        return true;
    }
    if (opts_.list_saves) {
        for (const auto& g : games_) {
            QString path = QString::fromStdString(g.path);
            std::printf("%s => %s\n", QFileInfo(path).fileName().toUtf8().constData(), library_save(path).toUtf8().constData());
            const GameVersions v = game_versions(path, g.core >= 0 && cores_[g.core].console == "DS");
            std::printf("   juego [%s] actualizacion [%s] dlc [%s] biblioteca [%s]\n", v.game.toUtf8().constData(),
                        v.update.toUtf8().constData(), v.dlc.toUtf8().constData(), v.summary.toUtf8().constData());
        }
        std::fflush(stdout);
        QTimer::singleShot(0, this, &QWidget::close);
        return true;
    }
    if (!opts_.properties_capture.isEmpty() && !opts_.games.isEmpty()) {
        QTimer::singleShot(300, this, [this] {
            run_game_action(opts_.games.front(), GameAction::Settings);
            close();
        });
        return true;
    }
    if (opts_.couch) set_couch_mode(true, false); // pruebas: sin guardarlo
    else if (opts_.frames <= 0 && settings_.value("sofa/activo", false).toBool()) set_couch_mode(true);
    claim_player_number();
    setWindowTitle(player_prefix() + "larpDs+");
    if (opts_.player == 1) startup_update_check(); // las ventanas de los demás jugadores no
    if (!opts_.games.isEmpty()) launch(opts_.games.front());
    else if (!opts_.forced_core.isEmpty()) launch(QString());
    else library_timer_.start(16);
    if (opts_.frames > 0 && !session_.active() && opts_.games.isEmpty()) {
        // Prueba de la biblioteca: captura tras unos instantes.
        if (const int idx = core_for_file(cores_, "x.app"); !opts_.test_cia.isEmpty() && idx >= 0)
            install_cia_from_library(QString(), cores_[idx], {opts_.test_cia});
        QTimer::singleShot(500, this, [this] {
            if (!opts_.screenshot.isEmpty()) {
                bool ok = grab().save(opts_.screenshot);
                std::printf("Captura %s: %s\n", ok ? "guardada" : "FALLÓ", opts_.screenshot.toUtf8().constData());
            }
            close();
        });
    }
    return true;
}

void MainWindow::build_library_page() {
    library_page_ = new LibraryPage(settings_, stack_);
    connect(library_page_, &LibraryPage::launch_requested, this, [this](const QString& p) { launch(p); });
    connect(library_page_, &LibraryPage::choose_folder_requested, this, &MainWindow::choose_folder);
    connect(library_page_, &LibraryPage::reload_requested, this, &MainWindow::reload_library);
    connect(library_page_, &LibraryPage::set_cover_requested, this, &MainWindow::set_cover);
    connect(library_page_, &LibraryPage::remove_cover_requested, this, &MainWindow::remove_cover);
    connect(library_page_, &LibraryPage::open_folder_requested, this, [](const QString& p) {
        QProcess::startDetached("explorer.exe", {"/select,", QDir::toNativeSeparators(p)});
    });
    // En cola: el menú ya está cerrado cuando se abre el juego o un diálogo.
    connect(library_page_, &LibraryPage::game_action_requested, this, &MainWindow::run_game_action, Qt::QueuedConnection);
}
QAction* MainWindow::add_action(QMenu* menu, const QString& text, const QKeySequence& key, void (MainWindow::*slot)()) {
    QAction* a = menu->addAction(text);
    if (!key.isEmpty()) {
        a->setShortcut(key);
        shortcut_actions_.push_back(a);
    }
    if (slot) connect(a, &QAction::triggered, this, slot);
    return a;
}

void MainWindow::build_menus() {
    // ---- Archivo
    QMenu* file = menuBar()->addMenu(T("&Archivo"));
    add_action(file, T("&Abrir juego…"), QKeySequence("Ctrl+O"), &MainWindow::open_game_dialog);
    recent_menu_ = file->addMenu(T("Juegos &recientes"));
    file->addSeparator();
    add_action(file, T("Elegir &carpeta de juegos…"), {}, &MainWindow::choose_folder);
    act_reload_ = add_action(file, T("Recargar los &juegos de la biblioteca"), QKeySequence("Ctrl+R"), &MainWindow::reload_library);
    connect(file->addAction(T("Recuperar juegos quitados de la biblioteca")), &QAction::triggered, this, [this] {
        settings_.remove("biblioteca/ocultos");
        if (!session_.active()) refresh_library();
    });
    act_close_ = add_action(file, T("&Volver a la biblioteca"), QKeySequence("Ctrl+W"), &MainWindow::back_to_library);
    file->addSeparator();
    act_save_ = add_action(file, T("&Guardar estado (ranura actual)"), QKeySequence("F5"), &MainWindow::save_state);
    act_load_ = add_action(file, T("C&argar estado (ranura actual)"), QKeySequence("F9"), &MainWindow::load_state);
    save_menu_ = file->addMenu(T("Guardar estado en…"));
    load_menu_ = file->addMenu(T("Cargar estado de…"));
    QMenu* slot_menu = file->addMenu(T("Ranura actual"));
    slot_group_ = new QActionGroup(this);
    for (int i = 0; i < 10; ++i) {
        QAction* a = slot_menu->addAction(QString(T("Ranura %1")).arg(i));
        a->setCheckable(true);
        a->setChecked(i == slot_);
        slot_group_->addAction(a);
        connect(a, &QAction::triggered, this, [this, i] { select_slot(i); });
    }
    slot_menu->addSeparator();
    QAction* prev_slot = add_action(slot_menu, T("Ranura anterior"), QKeySequence("F6"), nullptr);
    connect(prev_slot, &QAction::triggered, this, [this] { select_slot((slot_ + 9) % 10); });
    QAction* next_slot = add_action(slot_menu, T("Ranura siguiente"), QKeySequence("F7"), nullptr);
    connect(next_slot, &QAction::triggered, this, [this] { select_slot((slot_ + 1) % 10); });
    auto fill_slots = [this](QMenu* menu, bool saving) {
        menu->clear();
        for (int i = 0; i < 10; ++i) {
            std::string when = session_.state_time(i);
            QString text = QString(T("Ranura %1")).arg(i) + (when.empty() ? T("   (vacía)") : "   " + QString::fromStdString(when));
            QAction* a = menu->addAction(text);
            a->setEnabled(saving || !when.empty());
            connect(a, &QAction::triggered, this, [this, i, saving] {
                select_slot(i);
                if (saving) save_state(); else load_state();
            });
        }
    };
    connect(save_menu_, &QMenu::aboutToShow, this, [this, fill_slots] { fill_slots(save_menu_, true); });
    connect(load_menu_, &QMenu::aboutToShow, this, [this, fill_slots] { fill_slots(load_menu_, false); });
    file->addSeparator();
    QAction* quit = add_action(file, T("&Salir"), QKeySequence("Ctrl+Q"), nullptr);
    connect(quit, &QAction::triggered, this, &QWidget::close);
    build_file_extras(file, quit);

    // ---- Sistema
    QMenu* system = menuBar()->addMenu(T("&Sistema"));
    act_pause_ = add_action(system, T("&Pausa"), QKeySequence("Ctrl+P"), &MainWindow::toggle_pause);
    act_pause_->setCheckable(true);
    act_reset_ = add_action(system, T("&Reiniciar"), QKeySequence("F1"), &MainWindow::reset_game);
    act_stop_ = add_action(system, T("&Detener y volver al menú"), {}, &MainWindow::back_to_library);
    system->addSeparator();
    act_fast_ = system->addAction(T("&Avance rápido (o mantén Tab)"));
    act_fast_->setCheckable(true);
    connect(act_fast_, &QAction::toggled, this, [this](bool on) {
        fast_forward_ = on;
        if (!on) next_frame_ns_ = clock_.nsecsElapsed();
    });
    // La misma velocidad vale para el menú, Tab y el botón del mando.
    QMenu* speeds = system->addMenu(T("&Velocidad del avance rápido"));
    auto* speed_group = new QActionGroup(this);
    fast_speed_ = settings_.value("avance_rapido/velocidad", 0).toDouble();
    QAction* unlimited = nullptr;
    for (double s : {1.5, 2.0, 3.0, 4.0, 6.0, 0.0}) {
        if (s == 0) speeds->addSeparator();
        QString name = s == 0 ? QString(T("Sin límite (lo que dé el PC)")) : QString("%1x").arg(s);
        QAction* a = speeds->addAction(name);
        a->setCheckable(true);
        a->setChecked(s == fast_speed_);
        if (s == 0) unlimited = a;
        speed_group->addAction(a);
        connect(a, &QAction::triggered, this, [this, s, name] {
            fast_speed_ = s;
            next_frame_ns_ = clock_.nsecsElapsed();
            settings_.setValue("avance_rapido/velocidad", s);
            if (session_.active()) show_message(QString(T("Avance rápido: %1")).arg(name));
        });
    }
    if (!speed_group->checkedAction()) { fast_speed_ = 0; unlimited->setChecked(true); }
    if (opts_.test_fast >= 0) { fast_speed_ = opts_.test_fast; fast_forward_ = true; }
    system->addSeparator();
    act_cheats_ = add_action(system, T("&Trucos…"), QKeySequence("Ctrl+T"), &MainWindow::open_cheats);
    act_rewind_ = system->addAction(T("Activar &rebobinar (mantén R para usarlo)"));
    act_rewind_->setCheckable(true);
    act_rewind_->setChecked(settings_.value("rebobinar/activo", false).toBool());
    connect(act_rewind_, &QAction::toggled, this, [this](bool on) {
        settings_.setValue("rebobinar/activo", on);
        rewind_.clear();
        frames_since_snapshot_ = 0;
        if (session_.active()) show_message(on ? T("Rebobinar activado") : T("Rebobinar desactivado"));
    });

    build_system_extras(system);
    build_media_menu(system);

    build_multiplayer_menu(menuBar()->addMenu(T("&Multijugador")));

    // ---- Ver
    QMenu* view = menuBar()->addMenu(T("&Ver"));
    act_fullscreen_ = add_action(view, T("&Pantalla completa"), QKeySequence("F11"), &MainWindow::toggle_fullscreen);
    act_fullscreen_->setCheckable(true);
    act_couch_ = add_action(view, T("Modo &sofá (todo con el mando)"), QKeySequence("F10"), nullptr);
    act_couch_->setCheckable(true);
    connect(act_couch_, &QAction::triggered, this, [this](bool on) { set_couch_mode(on); });
    QMenu* size_menu = view->addMenu(T("&Tamaño de ventana"));
    for (int s = 1; s <= 4; ++s) {
        QAction* a = add_action(size_menu, QString("×%1").arg(s), QKeySequence(QString("Ctrl+%1").arg(s)), nullptr);
        connect(a, &QAction::triggered, this, [this, s] { set_window_scale(s); });
        scale_actions_.push_back(a);
    }
    view->addSeparator();
    QMenu* layout_menu = view->addMenu(T("&Disposición de pantallas"));
    layout_group_ = new QActionGroup(this);
    for (int i = 0; i < 4; ++i) {
        QAction* a = layout_menu->addAction(T(kLayoutNames[i]));
        a->setCheckable(true);
        layout_group_->addAction(a);
        connect(a, &QAction::triggered, this, [this, i] { set_layout(i); });
        layout_actions_.push_back(a);
    }
    act_swap_ = add_action(view, T("&Intercambiar pantallas"), QKeySequence("Ctrl+I"), &MainWindow::toggle_swap);
    act_swap_->setCheckable(true);
    act_split_ = add_action(view, T("Pantalla inferior en otra &ventana"), QKeySequence("Ctrl+D"), nullptr);
    act_split_->setCheckable(true);
    split_ = opts_.split || settings_.value("pantallas_separadas", false).toBool();
    act_split_->setChecked(split_);
    connect(act_split_, &QAction::triggered, this, [this](bool on) { set_split(on); });
    view->addSeparator();
    api_menu_ = view->addMenu(T("&Motor gráfico (3DS)"));
    api_group_ = new QActionGroup(this);
    for (const char* name : {"OpenGL", "Vulkan"}) {
        QAction* a = api_menu_->addAction(name);
        a->setCheckable(true);
        api_group_->addAction(a);
        connect(a, &QAction::triggered, this, [this, name] {
            if (session_.active() && session_.has_option(kApiKey)) store_option(kApiKey, name);
            else settings_.setValue(QString("opciones_Azahar/") + kApiKey, name);
            bool running_3ds = session_.active() && session_.has_option(kApiKey);
            show_message(running_3ds ? QString(T("Motor gráfico: %1 (se usará al volver a abrir el juego)")).arg(name)
                                     : QString(T("Motor gráfico de 3DS: %1")).arg(name));
        });
    }
    {
        QString api = settings_.value(QString("opciones_Azahar/") + kApiKey, "OpenGL").toString();
        for (QAction* a : api_group_->actions()) a->setChecked(a->text() == api || (a->text() == "OpenGL" && api != "Vulkan"));
    }
    resolution_menu_ = view->addMenu(T("&Resolución interna"));
    resolution_group_ = new QActionGroup(this);
    for (int f = 1; f <= 5; ++f) {
        QAction* a = resolution_menu_->addAction(QString("×%1  (%2×%3)").arg(f).arg(400 * f).arg(240 * f));
        a->setCheckable(true);
        resolution_group_->addAction(a);
        connect(a, &QAction::triggered, this, [this, f] { set_resolution(f); });
        resolution_actions_.push_back(a);
    }
    QMenu* filter_menu = view->addMenu(T("&Filtro de imagen"));
    filter_group_ = new QActionGroup(this);
    const char* filter_names[Video::FilterCount] = {
        N("Píxeles nítidos (recomendado)"), N("Suave"), N("Píxeles exactos (sin suavizar)"),
        N("Líneas de TV (scanlines)"), N("Rejilla LCD (como la pantalla real)")};
    // Antes había solo "Imagen suave": se respeta lo que tuviera elegido.
    int default_filter = settings_.value("imagen_suave", false).toBool() ? Video::FilterSmooth : Video::FilterSharp;
    int filter = std::clamp(settings_.value("imagen/filtro", default_filter).toInt(), 0, Video::FilterCount - 1);
    for (int i = 0; i < Video::FilterCount; ++i) {
        QAction* a = filter_menu->addAction(T(filter_names[i]));
        a->setCheckable(true);
        a->setChecked(i == filter);
        filter_group_->addAction(a);
        connect(a, &QAction::triggered, this, [this, i] { set_filter(i); });
    }
    QAction* next_filter = add_action(filter_menu, T("Siguiente filtro"), QKeySequence("F8"), nullptr);
    connect(next_filter, &QAction::triggered, this, [this] { set_filter((session_.video.filter() + 1) % Video::FilterCount); });
    build_view_extras(view);
    if (opts_.rewind_at > 0) { QSignalBlocker block(act_rewind_); act_rewind_->setChecked(true); } // sin guardarlo
    if (opts_.filter >= 0) filter = std::clamp(opts_.filter, 0, Video::FilterCount - 1);
    filter_group_->actions()[filter]->setChecked(true);
    session_.video.set_filter(filter);

    // ---- Config
    QMenu* config = menuBar()->addMenu(T("&Config"));
    struct ConfigEntry { const char* text; ConfigDialog::Page page; };
    const ConfigEntry entries[] = {
        {N("&Controles…"), ConfigDialog::PageControls},  {N("&Atajos del mando…"), ConfigDialog::PageHotkeys},
        {N("A&udio…"), ConfigDialog::PageAudio},         {N("&Carpetas…"), ConfigDialog::PageFolders},
        {N("&DS (BIOS e idioma)…"), ConfigDialog::PageDs},
    };
    for (const ConfigEntry& e : entries) {
        ConfigDialog::Page page = e.page;
        connect(config->addAction(T(e.text)), &QAction::triggered, this, [this, page] { open_config(page); });
    }
    config->addSeparator();
    act_core_options_ = add_action(config, T("&Opciones del núcleo…"), {}, &MainWindow::open_core_options);
    QAction* discord = config->addAction(T("Mostrar en &Discord a qué juegas"));
    discord->setCheckable(true);
    discord->setChecked(settings_.value("discord/activo", true).toBool());
    connect(discord, &QAction::toggled, this, [this](bool on) {
        settings_.setValue("discord/activo", on);
        discord_->set_enabled(on);
    });
    QAction* auto_covers = config->addAction(T("Descargar &portadas automáticamente"));
    auto_covers->setCheckable(true);
    auto_covers->setChecked(auto_covers_enabled());
    connect(auto_covers, &QAction::toggled, this, [this](bool on) {
        settings_.setValue("portadas/automaticas", on);
        if (on) {
            settings_.remove("portadas/no_encontradas");
            if (!session_.active()) refresh_library();
        } else {
            cover_queue_.clear();
        }
    });
    build_language_menu(config);

    // ---- Ayuda
    QMenu* help = menuBar()->addMenu(T("Ay&uda"));
    add_action(help, T("&Teclas y controles"), {}, &MainWindow::show_controls_help);
    build_update_menu(help);
    add_action(help, T("&Acerca de"), {}, &MainWindow::show_about);

    update_recent_menu();
}

// ==================================================================== Biblioteca

QString MainWindow::games_folder() const { return config_.games_dir; }

const MainWindow::RomCache& MainWindow::rom_data(const QString& path) {
    QFileInfo fi(path);
    RomCache& e = rom_cache_[fi.absoluteFilePath()];
    if (e.loaded && e.size == fi.size() && e.modified == fi.lastModified()) return e;
    e = RomCache{};
    e.loaded = true;
    e.size = fi.size();
    e.modified = fi.lastModified();
    RomInfo info;
    if (Archive::is_archive(path)) read_archive_info(path, info);
    else read_rom_info(path.toStdString(), info);
    e.title_id = info.title_id;
    e.version = info.version;
    e.version_major = info.version_major;
    if (!info.title.empty() || !info.game_code.empty()) {
        e.title = QString::fromStdString(info.title);
        e.subtitle = QString::fromStdString(info.subtitle);
        e.publisher = QString::fromStdString(info.publisher);
        e.code = QString::fromStdString(info.game_code);
        if (info.icon_w > 0)
            e.icon = QImage(reinterpret_cast<const uchar*>(info.icon_argb.data()), info.icon_w, info.icon_h,
                            QImage::Format_ARGB32).copy();
    }
    return e;
}

QString MainWindow::covers_dir() const { return base_dir_ + "portadas"; }

QString MainWindow::cheats_path(const QString& game) const {
    return base_dir_ + "trucos/" + game_file_stem(game) + ".txt";
}

void MainWindow::apply_cheats() {
    if (!session_.active()) return;
    std::vector<EmuSession::Cheat> list;
    int on = 0;
    for (const CheatEntry& c : read_cheat_file(cheats_path(QString::fromStdString(session_.game_path())))) {
        QString code = c.code;
        list.push_back({c.enabled, code.replace('\n', '+').toStdString()});
        on += c.enabled ? 1 : 0;
    }
    render_->make_current();
    session_.set_cheats(list);
    if (on > 0) std::printf("Trucos activos: %d\n", on);
}

void MainWindow::open_cheats() {
    if (!session_.active()) return;
    if (!session_.supports_cheats()) {
        QMessageBox::information(this, T("Trucos"), T("Este núcleo no admite trucos."));
        return;
    }
    QString path = cheats_path(QString::fromStdString(session_.game_path()));
    bool was_running = frame_timer_.isActive();
    frame_timer_.stop();
    session_.input.release_all();
    CheatsDialog dialog(read_cheat_file(path), QString::fromStdString(session_.console()), playing_title_, this);
    if (dialog.exec() == QDialog::Accepted) {
        if (!write_cheat_file(path, dialog.cheats()))
            QMessageBox::warning(this, T("Trucos"), T("No se pudo guardar el archivo de trucos:\n") + path);
        apply_cheats();
        int on = 0;
        for (const CheatEntry& c : dialog.cheats()) on += c.enabled ? 1 : 0;
        show_message(on ? QString(T("Trucos activos: %1")).arg(on) : QString(T("Sin trucos activos")));
    }
    next_frame_ns_ = clock_.nsecsElapsed();
    if (was_running) frame_timer_.start(0);
}

QString MainWindow::cover_path(const QString& game) const {
    QString stem = game_file_stem(game);
    for (const char* ext : {".png", ".jpg", ".jpeg"}) {
        QString p = covers_dir() + QDir::separator() + stem + ext;
        if (QFileInfo::exists(p)) return p;
    }
    return QString();
}

QString MainWindow::game_key(const QString& path) {
    const std::string id = installed_id(path.toStdString()); // instalado desde un .cia: vale aunque se mueva la carpeta
    QByteArray norm = id.empty() ? QFileInfo(path).absoluteFilePath().toLower().toUtf8() : QByteArray::fromStdString("instalado:" + id);
    return "juegos/" + QCryptographicHash::hash(norm, QCryptographicHash::Sha1).toHex().left(16);
}

QString MainWindow::display_title(const QString& path) {
    const RomCache& e = rom_data(path);
    return e.title.isEmpty() ? QString::fromStdString(title_from_path(path.toStdString())) : e.title;
}

// Versión del juego, su actualización y sus DLC. Azahar aplica lo instalado también a los .3ds y .cci sueltos.
MainWindow::GameVersions MainWindow::game_versions(const QString& path, bool ds) {
    const RomCache& rom = rom_data(path);
    GameVersions v;
    const QString original = T("original");
    if (ds) {
        if (rom.version < 0) return v;
        v.game = QString("Rev %1").arg(rom.version);
        if (rom.version == 0) v.game += " (" + original + ")";
        v.summary = v.game;
        return v;
    }
    int base = rom.version;
    if (!installed_id(path.toStdString()).empty())
        base = installed_title(session_.save_dir, rom.title_id, TitleKind::Game).version;
    auto number = [](int n) { return QString::fromStdString(version_text_3ds(n)); };
    // Al convertir un .cia en .cci se pierde el número exacto, pero dentro queda el mayor.
    const bool only_major = base <= 0 && rom.version_major > 0;
    QString brief;
    if (only_major) { v.game = QString(T("%1.x (no trae el número exacto)")).arg(rom.version_major); brief = QString("%1.x").arg(rom.version_major); }
    else if (base == 0) { v.game = number(0) + ", " + original; brief = original; }
    else if (base > 0) { v.game = number(base); brief = v.game.section(' ', 0, 0); }

    const InstalledTitle update = installed_title(session_.save_dir, rom.title_id, TitleKind::Update);
    const InstalledTitle dlc = installed_title(session_.save_dir, rom.title_id, TitleKind::Dlc);
    if (update.version >= 0) v.update = number(update.version);
    if (dlc.version >= 0)
        v.dlc = QString(T("%1 de %2 paquetes")).arg(dlc.contents).arg(dlc.total) + QString(" (v%1)").arg(dlc.version);

    QStringList parts;
    if (update.version >= 0) parts << QString(T("Actualizado a %1")).arg(v.update.section(' ', 0, 0));
    else if (!brief.isEmpty()) parts << QString(T("Versión %1")).arg(brief);
    if (dlc.version >= 0) parts << T("con DLC");
    v.summary = parts.join("  ·  ");
    return v;
}

void MainWindow::refresh_library() {
    QString folder = games_folder();
    games_ = scan_games(folder.toStdString(), cores_, [this](const std::string& p) {
        QString path = QString::fromStdString(p);
        return Archive::is_archive(path) ? core_index(path) : -1;
    });
    for (auto& g : scan_installed(session_.save_dir, cores_)) games_.push_back(std::move(g)); // la biblioteca los ordena
    QList<LibraryGame> list;
    QList<QString> without_cover;
    const QStringList hidden = settings_.value("biblioteca/ocultos").toStringList(); // "Quitar de la biblioteca"
    for (const auto& g : games_) {
        if (hidden.contains(game_key(QString::fromStdString(g.path)))) continue;
        LibraryGame lg;
        lg.path = QString::fromStdString(g.path);
        lg.console = g.core >= 0 ? QString::fromStdString(cores_[g.core].console) : "?";
        const RomCache& e = rom_data(lg.path);
        lg.title = e.title.isEmpty() ? QString::fromStdString(g.title) : e.title;
        lg.subtitle = installed_id(g.path).empty() ? e.subtitle : QString(T("Instalado"));
        lg.publisher = e.publisher;
        lg.version = game_versions(lg.path, lg.console == "DS").summary;
        lg.icon = e.icon;
        QString cover = cover_path(lg.path);
        if (!cover.isEmpty()) lg.cover = QImage(cover);
        else without_cover << lg.path;
        QString key = game_key(lg.path);
        lg.seconds = settings_.value(key + "/segundos", 0).toLongLong();
        lg.last_played = settings_.value(key + "/ultima").toDateTime();
        list << lg;
    }
    library_page_->set_games(list, folder);
    queue_auto_covers(without_cover);
    if (library_page_->selected_path().isEmpty() || first_refresh_) {
        library_page_->select(settings_.value("ultimo_juego").toString());
        first_refresh_ = false;
    }
}

void MainWindow::reload_library() {
    if (session_.active()) return;
    auto paths = [this] {
        QSet<QString> set;
        for (const auto& g : games_) set.insert(QString::fromStdString(g.path));
        return set;
    };
    const QSet<QString> before = paths();
    refresh_library();
    const QSet<QString> after = paths();
    const int added = int((after - before).size()), removed = int((before - after).size());
    QStringList parts;
    if (added > 0) parts << QString(T("nuevos: %1")).arg(added);
    if (removed > 0) parts << QString(T("ya no están: %1")).arg(removed);
    library_page_->show_note(parts.isEmpty() ? QString(T("Recargada, sin cambios")) : T("Recargada") + QString(" · ") + parts.join(" · "));
    library_page_->focus_list();
}

void MainWindow::set_cover(const QString& game) {
    QString file = QFileDialog::getOpenFileName(this, T("Elegir portada para ") + display_title(game), QString(),
                                                T("Imágenes (*.png *.jpg *.jpeg *.bmp *.gif)"));
    if (file.isEmpty()) return;
    QImage img(file);
    if (img.isNull()) {
        QMessageBox::warning(this, T("Portada"), T("No se pudo leer esa imagen."));
        return;
    }
    if (img.width() > 720 || img.height() > 720) img = img.scaled(720, 720, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    QDir().mkpath(covers_dir());
    QString stem = game_file_stem(game);
    for (const char* ext : {".jpg", ".jpeg"}) QFile::remove(covers_dir() + QDir::separator() + stem + ext);
    settings_.remove(game_key(game) + "/sin_portada");
    if (!img.save(covers_dir() + QDir::separator() + stem + ".png")) {
        QMessageBox::warning(this, T("Portada"), T("No se pudo guardar la portada en ") + covers_dir());
        return;
    }
    refresh_library();
    library_page_->select(game);
}

void MainWindow::remove_cover(const QString& game) {
    // Solo se borra la copia que guardamos en la carpeta portadas, nunca la imagen original.
    QString stem = game_file_stem(game);
    for (const char* ext : {".png", ".jpg", ".jpeg"}) QFile::remove(covers_dir() + QDir::separator() + stem + ext);
    settings_.setValue(game_key(game) + "/sin_portada", true); // que no se vuelva a descargar sola
    refresh_library();
    library_page_->select(game);
}

// ---- Tiempo jugado

void MainWindow::start_play_time(const QString& path) {
    play_path_ = opts_.frames > 0 ? QString() : path; // las pruebas automáticas no cuentan
    play_ms_ = 0;
    play_clock_.start();
    if (!play_path_.isEmpty()) {
        QString key = game_key(path);
        settings_.setValue(key + "/ruta", QDir::toNativeSeparators(path));
        settings_.setValue(key + "/ultima", QDateTime::currentDateTime().toString(Qt::ISODate));
    }
}

void MainWindow::pause_play_time(bool paused) {
    if (paused && play_clock_.isValid()) {
        play_ms_ += play_clock_.elapsed();
        play_clock_.invalidate();
    } else if (!paused && !play_clock_.isValid()) {
        play_clock_.start();
    }
}

void MainWindow::flush_play_time() {
    if (play_path_.isEmpty()) return;
    qint64 ms = play_ms_ + (play_clock_.isValid() ? play_clock_.elapsed() : 0);
    QString key = game_key(play_path_);
    settings_.setValue(key + "/segundos", settings_.value(key + "/segundos", 0).toLongLong() + ms / 1000);
    settings_.setValue(key + "/ultima", QDateTime::currentDateTime().toString(Qt::ISODate));
    play_path_.clear();
    play_ms_ = 0;
    play_clock_.invalidate();
}
void MainWindow::choose_folder() {
    QString dir = QFileDialog::getExistingDirectory(this, T("Carpeta de juegos"), games_folder());
    if (dir.isEmpty()) return;
    config_.games_dir = dir;
    settings_.setValue("carpeta_juegos", dir);
    refresh_library();
}

void MainWindow::open_game_dialog() {
    QStringList patterns;
    for (const auto& c : cores_) {
        QStringList exts;
        for (const auto& e : c.extensions) exts << "*." + QString::fromStdString(e);
        patterns << QString(T("Juegos de %1 (%2)")).arg(QString::fromStdString(c.console), exts.join(' '));
    }
    QStringList all;
    for (const auto& c : cores_) for (const auto& e : c.extensions) all << "*." + QString::fromStdString(e);
    all << Archive::patterns();
    patterns << QString(T("Juegos comprimidos (%1)")).arg(Archive::patterns().join(' '));
    patterns.prepend(QString(T("Todos los juegos (%1)")).arg(all.join(' ')));
    QString path = QFileDialog::getOpenFileName(this, T("Abrir juego"), games_folder(), patterns.join(";;"));
    if (!path.isEmpty()) launch(path);
}

bool MainWindow::launch(const QString& path) {
    QString native = QDir::toNativeSeparators(path);
    // Un juego instalado cambia de archivo al actualizarse: si ya no está, se abre el que lo sustituyó.
    if (const std::string id = installed_id(native.toStdString()); !id.empty() && !QFileInfo::exists(native))
        for (const auto& g : scan_installed(session_.save_dir, cores_))
            if (installed_id(g.path) == id) native = QString::fromStdString(g.path);
    std::string core_path = opts_.forced_core.toStdString(), console, core_name;
    if (core_path.empty()) {
        int idx = core_index(native);
        if (idx < 0) {
            QString msg = QString(T("No hay ningún núcleo para los archivos .%1")).arg(QFileInfo(path).suffix());
            std::fprintf(stderr, "%s\n", msg.toUtf8().constData());
            if (opts_.frames <= 0) QMessageBox::warning(this, T("Abrir juego"), msg);
            return false;
        }
        core_path = cores_[idx].path;
        console = cores_[idx].console;
        core_name = cores_[idx].name;
    }

    flush_play_time();
    frame_timer_.stop();
    library_timer_.stop();
    stack_->setCurrentWidget(render_container_);
    render_->make_current();
    std::printf("Abriendo: %s\n", native.isEmpty() ? "(sin juego)" : native.toUtf8().constData());
    std::string error;
    QString load_path = native; // lo que abre el núcleo: el juego, o su copia descomprimida
    if (Archive::is_archive(native)) {
        QString archive_error;
        load_path = prepare_archive(native, archive_error);
        if (load_path.isEmpty()) {
            back_to_library();
            if (!archive_error.isEmpty()) {
                std::fprintf(stderr, "Error: %s\n", archive_error.toUtf8().constData());
                if (opts_.frames <= 0)
                    QMessageBox::warning(this, T("Abrir juego"), QString(T("No se pudo abrir %1:\n%2")).arg(QFileInfo(path).fileName(), archive_error));
            }
            return false;
        }
        render_->make_current();
    }
    current_game_ = native;
    auto core_options = effective_options(core_name, native);
    ds_res_at_launch_ = core_options.count("melonds_resolucion") ? std::atoi(core_options["melonds_resolucion"].c_str()) : 1;
    add_launch_extras(core_name, core_options);
    if (!opts_.graphics_api.isEmpty()) core_options[kApiKey] = opts_.graphics_api.toStdString(); // pruebas
    if (!session_.start(core_path, load_path.toStdString(), console, core_options, error)) {
        QString msg = QString(T("No se pudo abrir %1:\n%2")).arg(QFileInfo(path).fileName(), QString::fromStdString(error));
        std::fprintf(stderr, "Error: %s\n", error.c_str());
        back_to_library();
        if (opts_.frames <= 0) QMessageBox::warning(this, T("Abrir juego"), msg);
        return false;
    }

    session_.input.set_stick_as_dpad(config_.ds_stick_dpad && session_.core_name() == "melonDS"); // ya se sabe el núcleo
    paused_ = false;
    act_pause_->setChecked(false);
    if (!native.isEmpty()) {
        if (opts_.player == 1) {
            settings_.setValue("ultimo_juego", native);
            add_recent(native);
        }
    }
    playing_title_ = native.isEmpty() ? QString::fromStdString(session_.game_title()) : display_title(native);
    setWindowTitle(player_prefix() + QString(T("%1 (%2) - larpDs+")).arg(playing_title_, QString::fromStdString(session_.console())));
    start_play_time(native);
    if (opts_.frames <= 0 && opts_.player == 1)
        discord_->set_playing(playing_title_, QString::fromStdString(session_.console()),
                              settings_.value(game_key(native) + "/portada_url").toString());
    apply_cheats();
    after_launch_extras();
    apply_split();
    update_actions();
    sync_view_menu();
    // El foco se pide otra vez enseguida: la primera vez la superficie del juego aún no está en pantalla
    // y Windows lo ignora (las teclas no llegaban hasta hacer clic en el juego).
    auto focus_game = [this] {
        if (!session_.active() || menu_open_ || QApplication::activeModalWidget() || QApplication::activePopupWidget() ||
            QGuiApplication::applicationState() != Qt::ApplicationActive) return;
        render_container_->setFocus();
        render_->requestActivate();
    };
    focus_game();
    for (int ms : {50, 300}) QTimer::singleShot(ms, this, focus_game);
    test_frame_ = 0;
    rewind_.clear();
    rewind_snapshots_ = 0;
    rewind_unavailable_ = false;
    rewind_interval_ = 4;
    frames_since_snapshot_ = 0;
    fps_count_ = 0;
    fps_timer_ns_ = next_frame_ns_ = clock_.nsecsElapsed();
    frame_timer_.start(0);
    return true;
}

void MainWindow::back_to_library() {
    flush_play_time();
    frame_timer_.stop();
    if (bottom_) bottom_->hide();
    if (session_.active() && render_->make_current()) session_.stop();
    paused_ = false;
    menu_open_ = false;
    session_.video.set_overlay_centered(false);
    message_.clear();
    current_game_.clear();
    if (discord_) discord_->clear();
    stack_->setCurrentWidget(library_page_);
    setWindowTitle(player_prefix() + "larpDs+");
    if (!isFullScreen() && !isMaximized()) resize(kLibraryWidth, kLibraryHeight);
    refresh_library();
    update_actions();
    sync_view_menu();
    library_page_->focus_list();
    library_timer_.start(16);
}

void MainWindow::update_recent_menu() {
    recent_menu_->clear();
    QStringList recent = settings_.value("recientes").toStringList();
    for (const QString& path : recent) {
        QAction* a = recent_menu_->addAction(installed_id(path.toStdString()).empty()
                                                  ? QString::fromStdString(title_from_path(path.toStdString())) : display_title(path));
        a->setToolTip(path);
        connect(a, &QAction::triggered, this, [this, path] { launch(path); });
    }
    if (recent.isEmpty()) recent_menu_->addAction(T("(ninguno)"))->setEnabled(false);
    else {
        recent_menu_->addSeparator();
        connect(recent_menu_->addAction(T("Borrar la lista")), &QAction::triggered, this, [this] {
            settings_.remove("recientes");
            update_recent_menu();
        });
    }
}

void MainWindow::add_recent(const QString& path) {
    QStringList recent = settings_.value("recientes").toStringList();
    recent.removeAll(path);
    recent.prepend(path);
    while (recent.size() > 10) recent.removeLast();
    settings_.setValue("recientes", recent);
    update_recent_menu();
}

// ==================================================================== Bucle de emulación

void MainWindow::tick() {
    if (!session_.active()) return;
    Input::PadPresses pad = session_.input.poll_pad();
    if (menu_open_) {
        couch_menu_input(pad.up, pad.down, pad.left, pad.right, pad.accept, pad.back || pad.menu);
        if (opts_.test_menu && opts_.frames > 0) { // pruebas: bajar dos opciones, capturar y seguir
            ++test_menu_ticks_;
            if (test_menu_ticks_ <= 2) couch_menu_input(false, true, false, false, false, false);
            if (test_menu_ticks_ == 6) {
                QString cap = opts_.screenshot.isEmpty() ? QString() : QFileInfo(opts_.screenshot).dir().filePath(
                                  QFileInfo(opts_.screenshot).completeBaseName() + QString("_menu%1.png").arg(test_index_ + 1));
                render_->present(cap);
                close_couch_menu();
                return;
            }
        }
        if (menu_open_) frame_timer_.start(16);
        return;
    }
    if (!process_pad_hotkeys()) return; // el atajo cerró el juego
    if (paused_) { frame_timer_.start(16); return; } // seguir leyendo el mando en pausa

    render_->make_current();
    if (opts_.rewind_at > 0 && test_frame_ == opts_.rewind_at) test_rewind_left_ = opts_.rewind_ticks;
    bool want_rewind = rewind_key_ || rewind_pad_ || test_rewind_left_ > 0;
    if (want_rewind && !rewind_empty_shown_) {
        if (!act_rewind_->isChecked()) {
            show_message(T("Rebobinar está desactivado: actívalo en Sistema → Activar rebobinar"));
            rewind_empty_shown_ = true;
        } else if (rewind_unavailable_) {
            show_message(T("Rebobinar no está disponible en 3DS (guardar el estado es demasiado lento)"));
            rewind_empty_shown_ = true;
        }
    }
    bool rewinding = want_rewind && act_rewind_->isChecked() && !rewind_unavailable_ && !in_room();
    if (test_rewind_left_ > 0) --test_rewind_left_;
    if (rewinding != was_rewinding_) {
        was_rewinding_ = rewinding;
        session_.audio.set_volume(config_.volume, config_.muted || rewinding); // el sonido al revés solo molesta
        session_.audio.clear();
        if (rewinding) show_message(T("⏪ Rebobinando…"));
        else refresh_message();
    }
    if (rewinding) {
        std::vector<unsigned char> state;
        if (rewind_.pop(state)) {
            session_.restore(state);
            frames_since_snapshot_ = 0;
        } else if (!rewind_empty_shown_) {
            show_message(T("No se puede rebobinar más"));
            rewind_empty_shown_ = true;
        }
        session_.run_frame(); // dibuja ese momento
    } else {
        session_.run_frame();
        if (!want_rewind) rewind_empty_shown_ = false;
        if (act_rewind_->isChecked() && !rewind_unavailable_ && !in_room() && ++frames_since_snapshot_ >= rewind_interval_) {
            frames_since_snapshot_ = 0;
            take_rewind_snapshot();
        }
    }
    if (session_.shutdown_requested()) { back_to_library(); return; }
    if (session_.take_geometry_changed()) fit_window(0);
    std::string core_message = session_.take_core_message();
    if (core_message.rfind("Fatal Error encountered (16)", 0) == 0) {
        // No es un error: Azahar avisa así (ShutdownRequested) de que el programa ha pedido cerrarse,
        // p. ej. al elegir "salir" o cuando un instalador termina.
        std::printf("El programa se cerró solo\n");
        back_to_library();
        library_page_->show_note(T("El juego se ha cerrado"));
        if (opts_.frames > 0) QTimer::singleShot(400, this, [this] { grab().save(opts_.screenshot); close(); }); // pruebas
        return;
    }
    if (!core_message.empty()) show_message(QString::fromStdString(core_message));

    // Modo de pruebas: guardar/cargar estado, N fotogramas, captura y siguiente juego.
    QString capture;
    bool test_done = false;
    ++test_frame_;
    if (test_index_ == 0) {
        if (test_frame_ == opts_.save_at) save_state();
        if (opts_.press_b_at > 0 && (test_frame_ == opts_.press_b_at || test_frame_ == opts_.press_b_at + 15)) {
            const bool down = test_frame_ == opts_.press_b_at;
            QKeyEvent key(down ? QEvent::KeyPress : QEvent::KeyRelease, Qt::Key_Z, Qt::NoModifier);
            handle_key(&key, down);
        }
        if (test_frame_ == opts_.load_at) load_state();
        if (opts_.test_lan == "buscar" && test_frame_ == 100) QTimer::singleShot(0, this, &MainWindow::open_lan);
        if (!opts_.test_room.isEmpty() && test_frame_ == 100) { open_rooms(RoomsDialog::Join); rooms_->test_start(opts_.test_room); }
        if (rooms_ && !opts_.test_room.isEmpty() && test_frame_ == opts_.frames - 60 && !opts_.screenshot.isEmpty()) {
            rooms_->grab().save(opts_.screenshot + ".sala.png");
            for (QMenu* m : menuBar()->findChildren<QMenu*>())
                if (m->actions().contains(act_room_create_)) m->grab().save(opts_.screenshot + ".menu.png");
        }
    }
    if (opts_.frames > 0 && test_frame_ == opts_.frames / 2) {
        for (const QString& kv : opts_.test_options) {
            int eq = kv.indexOf('=');
            if (eq > 0) session_.set_option(kv.left(eq).toStdString(), kv.mid(eq + 1).toStdString());
        }
        if (!opts_.test_cia.isEmpty())
            std::printf("Prueba .cia: soportado=%d resultado=%d\n", int(session_.supports_cia()),
                        session_.install_cia(QDir::toNativeSeparators(opts_.test_cia).toUtf8().toStdString()));
        if (opts_.test_stop) {
            act_stop_->trigger();
            std::printf("Detenido: activo=%d boton=%d instalar=%d\n", int(session_.active()), int(act_stop_->isEnabled()), int(act_cia_->isEnabled()));
            QTimer::singleShot(400, this, [this] { grab().save(opts_.screenshot); close(); });
            return;
        }
        if (opts_.test_menu) { test_menu_ticks_ = 0; open_couch_menu(); }
        if (opts_.test_stick) session_.input.set_test_right_stick(16000, 9000);
        if (opts_.test_shot) take_screenshot();
        if (opts_.test_record) toggle_recording();
        if (opts_.test_backup) {
            QString error;
            bool ok = make_backup(false, error);
            std::printf("Prueba copia: %d %s (%s)\n", int(ok), error.toUtf8().constData(), save_location().toUtf8().constData());
        }
        if (!opts_.test_amiibo.isEmpty())
            std::printf("Prueba amiibo: soportado=%d resultado=%d\n", int(session_.supports_amiibo()),
                        int(session_.load_amiibo(QDir::toNativeSeparators(opts_.test_amiibo).toUtf8().toStdString())));
        sync_view_menu();
    }
    if (opts_.frames > 0 && test_frame_ >= opts_.frames) {
        test_done = true;
        if (!opts_.screenshot.isEmpty()) capture = numbered(opts_.screenshot, test_index_, std::max<int>(1, int(opts_.games.size())));
    }

    render_->present(capture);
    if (session_.recorder.active()) record_frame();
    if (bottom_ && bottom_->isVisible()) {
        QString below;
        if (!capture.isEmpty()) { QFileInfo fi(capture); below = fi.dir().filePath(fi.completeBaseName() + "_abajo." + fi.suffix()); }
        bottom_->present(below);
    }

    if (test_done) {
        if (++test_index_ < opts_.games.size()) launch(opts_.games[test_index_]);
        else close();
        return;
    }

    // fps en el título
    ++fps_count_;
    qint64 now = clock_.nsecsElapsed();
    if (now - fps_timer_ns_ >= 1000000000LL) {
        double fps = fps_count_ * 1e9 / double(now - fps_timer_ns_);
        setWindowTitle(player_prefix() + QString(T("%1 (%2) - %3 fps - larpDs+"))
                           .arg(playing_title_, QString::fromStdString(session_.console()))
                           .arg(fps, 0, 'f', 1));
        if (opts_.test_fast >= 0) std::printf("Prueba avance: %.1f fps\n", fps);
        fps_timer_ns_ = now;
        fps_count_ = 0;
    }
    schedule_next_frame();
}

void MainWindow::take_rewind_snapshot() {
    QElapsedTimer t;
    t.start();
    std::vector<unsigned char> state = rewind_.recycled();
    if (!session_.snapshot(state)) return;
    size_t size = state.size();
    rewind_.push(std::move(state));
    // Cada cuánto guardar depende de lo que cueste: los estados de 3DS son mucho más grandes.
    // (la media descarta la primera vez, que reserva memoria)
    qint64 us = t.nsecsElapsed() / 1000;
    if (us > 60000) {
        // Azahar tarda casi medio segundo en guardar un estado: rebobinar daría tirones constantes.
        rewind_unavailable_ = true;
        rewind_.clear();
        std::printf("Rebobinar: no disponible con este núcleo (guardar un estado tarda %.0f ms)\n", us / 1000.0);
        return;
    }
    ++rewind_snapshots_;
    if (rewind_snapshots_ == 2) rewind_cost_us_ = us;
    else if (rewind_snapshots_ > 2) rewind_cost_us_ = (rewind_cost_us_ * 7 + us) / 8;
    if (rewind_snapshots_ >= 2)
        rewind_interval_ = rewind_cost_us_ < 1500 ? 2 : rewind_cost_us_ < 4000 ? 4 : rewind_cost_us_ < 8000 ? 10 : 20;
    if (rewind_snapshots_ == 6)
        std::printf("Rebobinar: estado de %.1f MB en %.1f ms, uno cada %d fotogramas\n",
                    size / 1048576.0, rewind_cost_us_ / 1000.0, rewind_interval_);
}

void MainWindow::schedule_next_frame() {
    qint64 now = clock_.nsecsElapsed();
    const bool fast = (fast_forward_ || fast_hold_ || fast_pad_) && !in_room(); // en una sala cortaría la conexión
    if (fast && fast_speed_ <= 0) {
        next_frame_ns_ = now;
        frame_timer_.start(0);
        return;
    }
    next_frame_ns_ += qint64(1e9 / (session_.fps() * (fast ? fast_speed_ : 1.0)));
    if (now - next_frame_ns_ > 250000000LL) next_frame_ns_ = now; // íbamos muy atrasados: no recuperar
    qint64 wait_ms = std::max<qint64>(0, (next_frame_ns_ - now) / 1000000);
    frame_timer_.start(int(wait_ms));
}

void MainWindow::library_tick() {
    // Mando en la biblioteca: cruceta o stick para elegir, LB/RB para cambiar de pestaña, A para jugar.
    Input::PadPresses pad = session_.input.poll_pad();
    if (!isActiveWindow() || stack_->currentWidget() != library_page_ || QApplication::activeModalWidget()) return;
    if (pad.up) library_page_->pad_move(Qt::Key_Up);
    if (pad.down) library_page_->pad_move(Qt::Key_Down);
    if (pad.left) library_page_->pad_move(Qt::Key_Left);
    if (pad.right) library_page_->pad_move(Qt::Key_Right);
    if (pad.prev_tab) library_page_->pad_tab(-1);
    if (pad.next_tab) library_page_->pad_tab(+1);
    if (pad.accept) library_page_->pad_accept();
    if (pad.favorite) library_page_->pad_favorite();
}
void MainWindow::render_requested() {
    // Repintar al redimensionar o en pausa (mientras corre, cada fotograma ya se dibuja).
    if (!session_.active()) return;
    render_->present();
    if (bottom_ && bottom_->isVisible()) bottom_->present();
}

// ==================================================================== Teclado

void MainWindow::handle_key(QKeyEvent* e, bool down) {
    if (couch_menu_key(e, down)) return;
    if (down && !e->isAutoRepeat()) {
        // Los atajos de los menús no llegan solos a la superficie OpenGL: se buscan aquí.
        QKeySequence seq(e->keyCombination());
        for (QAction* a : shortcut_actions_) {
            if (a->isEnabled() && a->shortcut() == seq) {
                a->trigger();
                return;
            }
        }
        if (e->key() == Qt::Key_Escape) {
            if (couch_) set_couch_mode(false);
            else if (isFullScreen()) toggle_fullscreen();
            else if (session_.active()) back_to_library();
            return;
        }
    }
    if (e->key() == Qt::Key_M && !(e->modifiers() & (Qt::ControlModifier | Qt::AltModifier))) {
        if (!e->isAutoRepeat()) Microphone::set_blowing(down);
        return;
    }
    if (e->key() == Qt::Key_R && !(e->modifiers() & (Qt::ControlModifier | Qt::AltModifier))) {
        if (!e->isAutoRepeat()) rewind_key_ = down;
        return;
    }
    if (e->key() == Qt::Key_Tab) {
        if (!e->isAutoRepeat()) {
            fast_hold_ = down;
            if (!down) next_frame_ns_ = clock_.nsecsElapsed();
        }
        return;
    }
    if (e->isAutoRepeat() || (e->modifiers() & (Qt::ControlModifier | Qt::AltModifier))) return;
    int key = e->key() == Qt::Key_Enter ? int(Qt::Key_Return) : e->key(); // Enter del teclado numérico = Intro
    for (int c = 0; c < CtlCount; ++c)
        if (config_.keys[c] == key) session_.input.set_control(c, down);
}

void MainWindow::keyPressEvent(QKeyEvent* e) {
    if (e->key() == Qt::Key_Escape && couch_) { set_couch_mode(false); return; }
    if (e->key() == Qt::Key_Escape && isFullScreen()) { toggle_fullscreen(); return; }
    QMainWindow::keyPressEvent(e);
}

// ==================================================================== Acciones

void MainWindow::toggle_pause() {
    if (!session_.active()) return;
    paused_ = !paused_;
    act_pause_->setChecked(paused_);
    pause_play_time(paused_);
    // En pausa el bucle sigue leyendo el mando (para quitarla con un atajo), sin emular.
    next_frame_ns_ = clock_.nsecsElapsed();
    frame_timer_.start(paused_ ? 16 : 0);
    refresh_message();
}

void MainWindow::reset_game() {
    if (!session_.active()) return;
    render_->make_current();
    session_.reset();
    apply_cheats();
    rewind_.clear();
    show_message(T("Juego reiniciado"));
}

void MainWindow::save_state() {
    if (!session_.active()) return;
    render_->make_current();
    std::string msg;
    session_.save_state(slot_, msg);
    show_message(QString::fromStdString(msg));
}

void MainWindow::load_state() {
    if (!session_.active()) return;
    if (in_room()) return show_message(T("Dentro de una sala no se pueden cargar estados: sal de ella primero"), 3500);
    render_->make_current();
    std::string msg;
    session_.load_state(slot_, msg);
    show_message(QString::fromStdString(msg));
}

void MainWindow::select_slot(int slot) {
    slot_ = slot;
    slot_group_->actions()[slot]->setChecked(true);
    if (!session_.active()) return;
    std::string when = session_.state_time(slot);
    show_message(when.empty() ? QString(T("Ranura %1  (vacía)")).arg(slot)
                              : QString(T("Ranura %1  ·  guardado %2")).arg(slot).arg(QString::fromStdString(when)));
}

void MainWindow::toggle_fullscreen() {
    if (isFullScreen()) {
        menuBar()->show();
        showNormal();
    } else {
        menuBar()->hide();
        showFullScreen();
    }
    act_fullscreen_->setChecked(isFullScreen());
}

void MainWindow::set_window_scale(int scale) { fit_window(scale); }

void MainWindow::fit_window(int scale) {
    if (!session_.active() || isFullScreen() || isMaximized()) return;
    const retro_game_geometry& g = session_.video.geometry();
    if (!g.base_width || !g.base_height) return;
    float aspect = g.aspect_ratio > 0 ? g.aspect_ratio : float(g.base_width) / float(g.base_height);
    bool split = split_ && bottom_ && bottom_->isVisible();
    if (split) aspect = float(g.base_width) / (float(g.base_height) / 2);

    // Tamaño "nativo" de la consola (en 3DS la resolución interna agranda la imagen).
    int native_h = int(g.base_height);
    if (session_.has_option(res_key(session_))) native_h /= std::max(1, current_res_factor());
    if (split) native_h /= 2;

    QRect avail = screen() ? screen()->availableGeometry() : QRect(0, 0, 1920, 1040);
    int max_h = std::min(900, avail.height() * 85 / 100), max_w = avail.width() * 90 / 100;
    int h = scale > 0 ? native_h * scale : ((max_h / native_h >= 2) ? native_h * (max_h / native_h) : max_h);
    int w = int(std::lround(h * aspect));
    if (w > max_w) { w = max_w; h = int(std::lround(w / aspect)); }
    QSize extra = size() - render_container_->size();
    resize(QSize(w, h) + extra);
}

void MainWindow::set_split(bool on) {
    split_ = on;
    act_split_->setChecked(on);
    if (!opts_.split) settings_.setValue("pantallas_separadas", on);
    apply_split();
    if (session_.active())
        show_message(on ? T("Pantalla inferior en otra ventana") : T("Las dos pantallas en esta ventana"));
}

void MainWindow::apply_split() {
    const LayoutKeys* keys = layout_keys(session_);
    bool on = split_ && keys;
    if (on) {
        // La segunda ventana recorta la imagen "arriba y abajo": se fuerza esa disposición
        // sin guardarla, para devolver la elegida al quitar la opción.
        session_.set_option(keys->key, keys->values[0]);
        session_.set_option(keys->swap_key, keys->swap_values[0]);
        render_->set_region(Video::RegionTop);
        if (!bottom_) {
            bottom_ = new BottomScreenWindow(this, render_);
            connect(bottom_, &BottomScreenWindow::closed, this, [this] {
                settings_.setValue("ventana_abajo/geometria", bottom_->geometry());
                QTimer::singleShot(0, this, [this] { set_split(false); });
            });
            QRect saved = settings_.value("ventana_abajo/geometria").toRect();
            if (saved.isValid() && screen() && QGuiApplication::screenAt(saved.center())) {
                bottom_->setGeometry(saved);
            } else {
                const retro_game_geometry& g = session_.video.geometry();
                int h = g.base_height ? int(g.base_height) / 2 : 240;
                if (session_.has_option(res_key(session_)))
                    h /= std::max(1, current_res_factor());
                QRect me = frameGeometry();
                bottom_->setGeometry(me.right() + 12, me.top() + 40, h * 2 * 4 / 3, h * 2);
            }
        }
        bottom_->show();
    } else {
        render_->set_region(Video::RegionAll);
        if (bottom_ && bottom_->isVisible()) {
            settings_.setValue("ventana_abajo/geometria", bottom_->geometry());
            bottom_->hide();
        }
        if (keys) { // volver a la disposición elegida por el usuario
            auto saved = effective_options(session_.core_name(), current_game_);
            for (const char* k : {keys->key, keys->swap_key}) {
                auto it = saved.find(k);
                const auto& info = session_.env().option_info;
                std::string value = it != saved.end() ? it->second
                                  : info.count(k) && !info.at(k).values.empty() ? info.at(k).values[0] : "";
                if (!value.empty()) session_.set_option(k, value);
            }
        }
    }
    sync_view_menu();
    if (session_.active()) {
        fit_window(0);
        render_requested();
    }
}

void MainWindow::set_layout(int layout) {
    const LayoutKeys* keys = layout_keys(session_);
    if (!keys) return;
    session_.set_option(keys->key, keys->values[layout]);
    store_option(keys->key, keys->values[layout]);
    show_message(QString(T("Pantallas: %1")).arg(T(kLayoutNames[layout])));
}

void MainWindow::toggle_swap() {
    const LayoutKeys* keys = layout_keys(session_);
    if (!keys) return;
    bool swapped = session_.option(keys->swap_key) == keys->swap_values[1];
    const char* value = keys->swap_values[swapped ? 0 : 1];
    session_.set_option(keys->swap_key, value);
    store_option(keys->swap_key, value);
    act_swap_->setChecked(!swapped);
    show_message(swapped ? T("Pantallas en su orden normal") : T("Pantallas intercambiadas"));
}

// Escala con la que sale la imagen ahora mismo (1 si el núcleo no tiene resolución interna).
int MainWindow::current_res_factor() const {
    if (!session_.active() || !session_.has_option(res_key(session_))) return 1;
    if (session_.core_name() == "melonDS" && ds_res_at_launch_ <= 1) return 1; // DS sin reabrir: imagen normal
    return std::max(1, std::atoi(session_.option(res_key(session_)).c_str()));
}

void MainWindow::set_resolution(int factor) {
    if (!session_.has_option(res_key(session_))) return;
    if (session_.core_name() == "melonDS" && ds_res_at_launch_ <= 1 && factor > 1) {
        // En DS la resolución aumentada usa otro renderizador: hay que volver a abrir el juego.
        store_option(res_key(session_), std::to_string(factor));
        if (!reopen_game(QString(T("La resolución ×%1 de DS se aplica al volver a abrir el juego.")).arg(factor)))
            sync_view_menu();
        return;
    }
    session_.set_option(res_key(session_), std::to_string(factor));
    store_option(res_key(session_), std::to_string(factor));
    session_.video.set_native_scale(factor);
    show_message(QString(T("Resolución interna ×%1")).arg(factor));
}

void MainWindow::set_filter(int filter) {
    filter = std::clamp(filter, 0, Video::FilterCount - 1);
    filter_group_->actions()[filter]->setChecked(true);
    session_.video.set_filter(filter);
    if (per_game_active()) settings_.setValue(per_game_group() + "/filtro", filter);
    else settings_.setValue("imagen/filtro", filter);
    if (session_.active()) show_message(T("Filtro: ") + filter_group_->actions()[filter]->text());
    render_requested();
}

void MainWindow::open_core_options() {
    if (!session_.active()) return;
    const CoreEnvState& env = session_.env();
    EmuSession::OptionList options{env.option_order, env.option_info, env.options};
    if (!edit_options(QString(T("Opciones de %1 (%2)"))
                          .arg(QString::fromStdString(session_.core_name()), QString::fromStdString(session_.console())),
                      T("Algunas opciones solo se aplican al volver a abrir el juego."), options))
        return;
    for (const std::string& key : options.order) {
        const std::string& value = options.values[key];
        if (value != session_.option(key)) {
            session_.set_option(key, value);
            store_option(key, value);
        }
    }
    sync_view_menu();
}

bool MainWindow::edit_options(const QString& title, const QString& note_text, EmuSession::OptionList& options, bool* reset) {
    QDialog dialog(this);
    dialog.setWindowTitle(title);
    auto* outer = new QVBoxLayout(&dialog);
    auto* note = new QLabel(note_text, &dialog);
    note->setWordWrap(true);
    outer->addWidget(note);
    auto* scroll = new QScrollArea(&dialog);
    scroll->setWidgetResizable(true);
    auto* inner = new QWidget(scroll);
    auto* form = new QFormLayout(inner);
    std::map<std::string, QComboBox*> boxes;
    for (const std::string& key : options.order) {
        const CoreOption& info = options.info.at(key);
        if (info.values.size() < 2) continue;
        auto* box = new QComboBox(inner);
        for (const auto& v : info.values) box->addItem(QString::fromStdString(v));
        box->setCurrentText(QString::fromStdString(options.values[key]));
        box->setToolTip(QString::fromStdString(key));
        form->addRow(QString::fromStdString(info.description), box);
        boxes[key] = box;
    }
    if (boxes.empty()) form->addRow(new QLabel(T("Este núcleo no tiene opciones."), inner));
    scroll->setWidget(inner);
    outer->addWidget(scroll, 1);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    buttons->button(QDialogButtonBox::Ok)->setText(T("Aceptar"));
    buttons->button(QDialogButtonBox::Cancel)->setText(T("Cancelar"));
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    if (reset) {
        auto* general = buttons->addButton(T("Usar los ajustes generales"), QDialogButtonBox::ResetRole);
        connect(general, &QPushButton::clicked, &dialog, [&dialog, reset] { *reset = true; dialog.accept(); });
    }
    outer->addWidget(buttons);
    dialog.resize(640, 560);
    if (dialog.exec() != QDialog::Accepted) return false;
    for (const auto& [key, box] : boxes) options.values[key] = box->currentText().toStdString();
    return true;
}

void MainWindow::show_controls_help() {
    QString buttons;
    for (int i = 0; i < CtlCount; ++i)
        buttons += QString("<tr><td>%1</td><td>%2</td><td>%3</td></tr>")
                       .arg(T(kControlInfo[i].name), key_name(config_.keys[i]).toHtmlEscaped(),
                            pad_code_name(config_.pad[i]));
    QString hotkeys;
    for (int i = 0; i < HkCount; ++i)
        hotkeys += QString(T("%1: %2<br>")).arg(T(kHotkeyInfo[i].name), hotkey_name(config_.hotkeys[i]));
    QMessageBox::information(this, T("Teclas y controles"),
        T("<b>Botones</b> (se cambian en Config → Controles)"
        "<table cellspacing='0' cellpadding='2'><tr><th align='left'>Consola</th><th align='left'>Teclado</th>"
        "<th align='left'>Mando</th></tr>") + buttons + T("</table>Ratón: clic izquierdo = pantalla táctil · clic derecho y arrastrar = inclinar la consola (giroscopio)<br>Mando: stick derecho = cursor táctil, pulsarlo (R3) = tocar · sensores del mando = giroscopio<br><br>"
        "<b>Atajos del mando</b><br>") + hotkeys + T("<br>"
        "<b>Atajos del teclado</b><br>"
        "Ctrl+R: recargar los juegos de la biblioteca · F5 / F9: guardar / cargar estado · F6 / F7: ranura anterior / siguiente<br>"
        "Ctrl+T: trucos · Ctrl+P: pausa · F1: reiniciar · Tab (mantener): avance rápido · R (mantener): rebobinar · M (mantener): soplar al micrófono · F10: modo sofá<br>F12: captura de pantalla · Mayús+F12: grabar vídeo (carpeta «capturas»)<br>"
        "F11: pantalla completa · Ctrl+1…4: tamaño · Ctrl+I: intercambiar pantallas · Ctrl+D: pantalla inferior en otra ventana · F8: siguiente filtro<br>"
        "Esc: salir de pantalla completa o volver a la biblioteca"));
}
void MainWindow::show_about() {
    QMessageBox::about(this, T("Acerca de"),
        QString("<b>larpDs+ " MAXDS_VERSION "</b> &mdash; ") + T("emulador de DS y 3DS") + "<br>"
        "<a href='https://github.com/" MAXDS_REPO "'>github.com/" MAXDS_REPO "</a><br><br>" +
        T("Programa que reúne dos emuladores libres:") + "<br>"
        "· <b>melonDS</b> (Nintendo DS) — GPLv3<br>"
        "· <b>Azahar</b> (Nintendo 3DS) — GPLv3<br><br>" +
        T("Interfaz hecha con Qt %1 (LGPLv3) y SDL2 (zlib).").arg(QT_VERSION_STR) + "<br>" +
        T("Este programa se distribuye bajo la licencia GPLv3.") + "<br><br>" +
        T("No incluye juegos, BIOS ni claves: usa los tuyos."));
}

// ==================================================================== Estado de los menús

void MainWindow::update_actions() {
    sync_media_menu();
    bool active = session_.active();
    for (QAction* a : {act_close_, act_stop_, act_pause_, act_reset_, act_save_, act_load_, act_core_options_, act_fast_, act_cheats_})
        a->setEnabled(active);
    act_reload_->setEnabled(!active);
    save_menu_->setEnabled(active);
    load_menu_->setEnabled(active);
    for (QAction* a : scale_actions_) a->setEnabled(active);
    sync_extra_menus();
}

void MainWindow::sync_view_menu() {
    const LayoutKeys* keys = layout_keys(session_);
    for (int i = 0; i < 4; ++i) {
        QAction* a = layout_actions_[i];
        bool supported = keys && session_.env().option_info.count(keys->key) &&
                         [&] {
                             const auto& vals = session_.env().option_info.at(keys->key).values;
                             return std::find(vals.begin(), vals.end(), keys->values[i]) != vals.end();
                         }();
        a->setEnabled(supported && !split_);
        a->setChecked(supported && session_.option(keys->key) == keys->values[i]);
    }
    act_swap_->setEnabled(keys && session_.has_option(keys->swap_key) && !split_);
    act_split_->setEnabled(keys != nullptr);
    act_swap_->setChecked(keys && session_.option(keys->swap_key) == keys->swap_values[1]);

    bool has_res = session_.active() && session_.has_option(res_key(session_));
    resolution_menu_->setEnabled(has_res);
    int factor = has_res ? current_res_factor() : 0;
    bool ds = has_res && session_.core_name() == "melonDS";
    for (int i = 0; i < resolution_actions_.size(); ++i) {
        resolution_actions_[i]->setChecked(factor == i + 1);
        int f = i + 1;
        resolution_actions_[i]->setText(QString("×%1  (%2×%3)").arg(f).arg((ds ? 256 : 400) * f).arg((ds ? 192 : 240) * f));
    }
    session_.video.set_native_scale(has_res ? factor : 1);
}

// ==================================================================== Opciones guardadas

std::map<std::string, std::string> MainWindow::saved_options(const std::string& core_name) {
    std::map<std::string, std::string> out;
    if (core_name.empty()) return out;
    settings_.beginGroup("opciones_" + QString::fromStdString(core_name));
    for (const QString& key : settings_.childKeys()) out[key.toStdString()] = settings_.value(key).toString().toStdString();
    settings_.endGroup();
    return out;
}

void MainWindow::store_option(const std::string& key, const std::string& value) {
    if (!session_.active()) return;
    QString group = per_game_active() ? per_game_group() + "/opciones"
                                      : "opciones_" + QString::fromStdString(session_.core_name());
    settings_.setValue(group + "/" + QString::fromStdString(key), QString::fromStdString(value));
}

// ==================================================================== Avisos en pantalla

void MainWindow::show_message(const QString& text, int ms) {
    message_ = text;
    std::printf("[aviso] %s\n", text.toUtf8().constData());
    refresh_message();
    message_timer_.start(ms);
}

void MainWindow::refresh_message() {
    if (!render_ || !render_->make_current()) return;
    if (menu_open_ && session_.active()) { draw_couch_menu(); return; }
    session_.video.set_overlay_centered(false);
    QString text = !message_.isEmpty() ? message_ : (paused_ ? QString(T("En pausa  ·  Ctrl+P para seguir")) : QString());
    if (text.isEmpty() || !session_.active()) {
        session_.video.clear_overlay();
    } else {
        qreal dpr = render_->devicePixelRatio();
        QFont f = font();
        f.setPointSizeF(f.pointSizeF() * 1.2);
        QFontMetrics fm(f);
        int w = fm.horizontalAdvance(text) + 34, h = fm.height() + 18;
        QImage img(int(w * dpr), int(h * dpr), QImage::Format_RGB32);
        img.setDevicePixelRatio(dpr);
        img.fill(QColor(30, 32, 40));
        QPainter p(&img);
        p.fillRect(QRectF(0, 0, 5, h), QColor(76, 123, 240));
        p.setPen(QColor(242, 243, 247));
        p.setFont(f);
        p.drawText(QRectF(17, 0, w - 20, h), Qt::AlignVCenter | Qt::AlignLeft, text);
        p.end();
        session_.video.set_overlay(reinterpret_cast<const uint32_t*>(img.constBits()), img.width(), img.height());
    }
    if (paused_ || !frame_timer_.isActive()) render_->present();
}

// ==================================================================== Ventana

void MainWindow::closeEvent(QCloseEvent* e) {
    flush_play_time();
    frame_timer_.stop();
    library_timer_.stop();
    if (bottom_) {
        if (bottom_->isVisible()) settings_.setValue("ventana_abajo/geometria", bottom_->geometry());
        delete bottom_;
        bottom_ = nullptr;
    }
    if (session_.active() && render_->make_current()) session_.stop();
    QMainWindow::closeEvent(e);
}

void MainWindow::dragEnterEvent(QDragEnterEvent* e) {
    if (e->mimeData()->hasUrls()) e->acceptProposedAction();
}

void MainWindow::dropEvent(QDropEvent* e) {
    const QList<QUrl> urls = e->mimeData()->urls();
    if (urls.isEmpty() || !urls.front().isLocalFile()) return;
    QString path = urls.front().toLocalFile();
    if (QFileInfo(path).isDir()) {
        config_.games_dir = path;
        settings_.setValue("carpeta_juegos", path);
        refresh_library();
    } else {
        launch(path);
    }
}

// ==================================================================== Configuración

void MainWindow::apply_config() {
    auto dir = [this](const QString& value, const char* fallback) {
        QString d = value.isEmpty() ? base_dir_ + fallback : QDir::toNativeSeparators(value);
        if (!d.endsWith('\\')) d += '\\';
        return d.toStdString();
    };
    session_.system_dir = dir(config_.system_dir, "system");
    session_.save_dir = dir(config_.saves_dir, "saves");
    session_.states_dir = dir(config_.states_dir, "states");
    session_.input.set_pad_map(config_.pad);
    session_.input.set_dead_zones(config_.dead_left, config_.dead_right);
    session_.input.set_stick_as_dpad(config_.ds_stick_dpad && session_.core_name() == "melonDS");
    session_.input.release_all();
    session_.audio.set_volume(config_.volume, config_.muted);
}

bool MainWindow::process_pad_hotkeys() {
    std::vector<int> suppressed;
    bool still_running = true;
    for (int i = 0; i < HkCount; ++i) {
        const auto& codes = config_.hotkeys[i];
        bool any = false, all = true;
        for (int c : codes) {
            if (c == PadCode::kNone) continue;
            any = true;
            all = all && session_.input.active(c);
        }
        bool active = any && all;
        if (active)
            for (int c : codes) if (c != PadCode::kNone) suppressed.push_back(c);
        bool pressed = active && !hotkey_prev_[i];
        hotkey_prev_[i] = active;
        if (i == HkRewind) {
            rewind_pad_ = active;
            continue;
        }
        if (i == HkFast) {
            if (fast_pad_ && !active) next_frame_ns_ = clock_.nsecsElapsed();
            fast_pad_ = active;
            continue;
        }
        if (!pressed) continue;
        switch (i) {
        case HkSave:     save_state(); break;
        case HkLoad:     load_state(); break;
        case HkPause:    toggle_pause(); break;
        case HkSlotNext: select_slot((slot_ + 1) % 10); break;
        case HkLibrary:  open_couch_menu(); break;
        }
        if (!still_running) break;
    }
    session_.input.set_suppressed(std::move(suppressed));
    return still_running && session_.active();
}

void MainWindow::open_config(ConfigDialog::Page page) {
    // Detener el juego mientras la ventana está abierta (también lee el mando).
    bool was_running = frame_timer_.isActive();
    bool library_running = library_timer_.isActive();
    frame_timer_.stop();
    library_timer_.stop();
    session_.input.release_all();

    ConfigDialog dialog(config_, session_.input, base_dir_, this);
    dialog.show_page(page);
    bool accepted = dialog.exec() == QDialog::Accepted;
    if (accepted) {
        AppConfig old = config_;
        config_ = dialog.config();
        config_.save(settings_);
        apply_config();
        if (config_.games_dir != old.games_dir && stack_->currentWidget() == library_page_) refresh_library();
        bool ds_changed = config_.ds_bios != old.ds_bios || config_.ds_language != old.ds_language ||
                          config_.ds_dsi != old.ds_dsi;
        bool dirs_changed = config_.saves_dir != old.saves_dir || config_.system_dir != old.system_dir;
        if (session_.active() && (dirs_changed || (ds_changed && session_.console() == T("DS"))))
            show_message(T("Algunos cambios se aplicarán al volver a abrir el juego"), 4000);
        else if (session_.active())
            show_message(T("Configuración guardada"));
    }
    session_.input.release_all();
    if (session_.active() && (was_running || paused_)) {
        next_frame_ns_ = clock_.nsecsElapsed();
        frame_timer_.start(0);
    }
    if (library_running) library_timer_.start(16);
    if (session_.active()) render_container_->setFocus();
}
