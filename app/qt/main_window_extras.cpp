// Extras de la ventana principal: micrófono, ranura GBA, instalar .cia, amiibo, 3D estereoscópico,
// texturas HD, ajustes propios de cada juego y gestión de partidas (copias, importar, exportar).
#ifdef _WIN32
#include <windows.h>
#include <shlobj.h>
#endif
#include <QClipboard>
#include <QGuiApplication>
#include <QStandardPaths>
#include "archive.h"
#include "cheats.h"
#include "game_properties.h"
#include "library_page.h"
#include "rooms_dialog.h"
#include "tr.h"
#include "main_window.h"

#include <QApplication>
#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QInputDialog>
#include <QLocale>
#include <QMenu>
#include <QLineEdit>
#include <QMessageBox>
#include <QProcess>
#include <QProgressDialog>
#include <QPushButton>
#include <QRegularExpression>
#include <QSignalBlocker>
#include <QTabWidget>
#include <QTimer>
#include <QUrl>
#include <QtEndian>
#include <atomic>
#include <chrono>
#include <functional>
#include <thread>

#include "microphone.h"
#include "rom_info.h"

namespace {

const char* kStereoKey = "citra_render_3d";
const char* kDepthKey = "citra_factor_3d";
const char* kTexturesKey = "citra_custom_textures";
const char* kGraphicsApiKey = "citra_graphics_api"; // nunca se cambia con el juego en marcha
// Servidores de fans que sustituyen a Nintendo WFC: con su DNS, el juego los encuentra solo.
constexpr const char* kOnlineKey = "internet/dns";
struct OnlineServer { const char* name; const char* dns; };
constexpr OnlineServer kOnlineServers[] = {
    {N("Pokémon Classic / Kaeru WFC (recomendado)"), "178.62.43.212"},
    {N("WiiLink WFC"), "5.161.56.11"},
    {N("Wiimmfi (solo con juegos parcheados)"), "95.217.77.181"}, // sin parchear: error 20100
};
bool valid_dns(const QString& text) {
    static const QRegularExpression ip("^(25[0-5]|2[0-4]\\d|1?\\d?\\d)(\\.(25[0-5]|2[0-4]\\d|1?\\d?\\d)){3}$");
    return ip.match(text).hasMatch();
}
const char* kGbaVar = "maxds_gba_rom";             // variable oculta que lee el núcleo de DS

struct NamedValue { const char* value; const char* name; };
const NamedValue kStereoModes[] = {
    {"off", N("Apagado (2D)")},
    {"anaglyph", N("Anaglifo (gafas rojo/cian)")},
    {"side-by-side", N("Lado a lado")},
    {"side-by-side-full", N("Lado a lado (ancho completo)")},
    {"interlaced", N("Entrelazado (pantallas 3D)")},
    {"cardboard", N("Cardboard VR")},
};
const int kDepths[] = {25, 50, 75, 100};

// Copia una carpeta entera (crea el destino).
bool copy_dir(const QString& from, const QString& to) {
    QDir src(from);
    if (!src.exists() || !QDir().mkpath(to)) return false;
    QDirIterator it(from, QDir::Files | QDir::Hidden | QDir::NoDotAndDotDot, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        QString file = it.next();
        QString target = to + "/" + src.relativeFilePath(file);
        QDir().mkpath(QFileInfo(target).absolutePath());
        QFile::remove(target);
        if (!QFile::copy(file, target)) return false;
    }
    return true;
}

bool copy_path(const QString& from, const QString& to_dir) {
    QFileInfo fi(from);
    if (fi.isDir()) return copy_dir(from, to_dir + "/" + fi.fileName());
    QDir().mkpath(to_dir);
    return QFile::copy(from, to_dir + "/" + fi.fileName());
}

QString hex_id(uint64_t v, int digits) { return QString("%1").arg(v, digits, 16, QChar('0')); }

// Partidas de DeSmuME (.dsv): la partida real más un pie de texto que hay que quitar.
QByteArray strip_desmume_footer(const QByteArray& data) {
    int pos = data.lastIndexOf("|<--Snip above here");
    return pos > 0 ? data.left(pos) : data;
}

} // namespace

// ==================================================================== Menús

void MainWindow::build_file_extras(QMenu* file, QAction* before) {
    saves_menu_ = new QMenu(T("&Partida guardada"), file);
    file->insertMenu(before, saves_menu_);
    file->insertSeparator(before);
    connect(saves_menu_->addAction(T("Hacer &copia de seguridad ahora")), &QAction::triggered, this, &MainWindow::backup_now);
    connect(saves_menu_->addAction(T("&Restaurar una copia…")), &QAction::triggered, this, &MainWindow::restore_backup);
    saves_menu_->addSeparator();
    act_import_save_ = saves_menu_->addAction(T("&Importar partida…"));
    connect(act_import_save_, &QAction::triggered, this, &MainWindow::import_save);
    act_export_save_ = saves_menu_->addAction(T("&Exportar partida…"));
    connect(act_export_save_, &QAction::triggered, this, &MainWindow::export_save);
    saves_menu_->addSeparator();
    connect(saves_menu_->addAction(T("Abrir carpeta de &copias")), &QAction::triggered, this, &MainWindow::open_saves_folder);
}

void MainWindow::build_system_extras(QMenu* system) {
    system->addSeparator();
    act_per_game_ = system->addAction(T("Ajustes &propios para este juego"));
    act_per_game_->setCheckable(true);
    connect(act_per_game_, &QAction::triggered, this, [this](bool on) { set_per_game(on); });

    system->addSeparator();
    mic_menu_ = system->addMenu(T("&Micrófono"));
    mic_group_ = new QActionGroup(this);
    const char* mic_names[] = {N("Micrófono del PC (y M para soplar)"), N("Solo la tecla M (soplar)"), N("Apagado")};
    int mode = std::clamp(settings_.value("microfono/modo", 0).toInt(), 0, 2);
    Microphone::set_mode(Microphone::Mode(mode));
    if (opts_.blow) Microphone::set_blowing(true);
    for (int i = 0; i < 3; ++i) {
        QAction* a = mic_menu_->addAction(T(mic_names[i]));
        a->setCheckable(true);
        a->setChecked(i == mode);
        mic_group_->addAction(a);
        connect(a, &QAction::triggered, this, [this, i] {
            settings_.setValue("microfono/modo", i);
            Microphone::set_mode(Microphone::Mode(i));
            if (session_.active()) show_message(T("Micrófono: ") + mic_group_->actions()[i]->text());
        });
    }
    // Si Windows no deja usar el micro (permisos), avisar una vez.
    auto* mic_check = new QTimer(this);
    connect(mic_check, &QTimer::timeout, this, [this] {
        if (Microphone::take_failure() && session_.active())
            show_message(T("No se pudo usar el micrófono del PC (mira los permisos de micrófono de Windows). "
                         "Puedes soplar con la tecla M."), 6000);
    });
    mic_check->start(1000);

    act_gba_ = system->addAction(T("Ranura &GBA (DS)…"));
    connect(act_gba_, &QAction::triggered, this, &MainWindow::choose_gba_cart);
    act_cia_ = system->addAction(T("&Instalar .cia (juego, actualización o DLC)…"));
    connect(act_cia_, &QAction::triggered, this, &MainWindow::install_cia);
    amiibo_menu_ = system->addMenu(T("Ami&ibo (3DS)"));
    connect(amiibo_menu_->addAction(T("&Poner amiibo…")), &QAction::triggered, this, &MainWindow::insert_amiibo);
    connect(amiibo_menu_->addAction(T("&Quitar amiibo")), &QAction::triggered, this, [this] {
        session_.remove_amiibo();
        show_message(T("Amiibo quitado"));
    });
}

void MainWindow::build_view_extras(QMenu* view) {
    view->addSeparator();
    stereo_menu_ = view->addMenu(T("3D &estereoscópico (3DS)"));
    stereo_group_ = new QActionGroup(this);
    for (const NamedValue& m : kStereoModes) {
        QAction* a = stereo_menu_->addAction(T(m.name));
        a->setCheckable(true);
        a->setData(QString(m.value));
        stereo_group_->addAction(a);
        QString value = m.value;
        connect(a, &QAction::triggered, this, [this, value] { set_stereo(value); });
    }
    stereo_menu_->addSeparator();
    depth_menu_ = stereo_menu_->addMenu(T("&Profundidad"));
    depth_group_ = new QActionGroup(this);
    for (int d : kDepths) {
        QAction* a = depth_menu_->addAction(QString("%1 %").arg(d));
        a->setCheckable(true);
        a->setData(d);
        depth_group_->addAction(a);
        connect(a, &QAction::triggered, this, [this, d] { set_stereo_depth(d); });
    }
    act_textures_ = view->addAction(T("&Texturas HD (3DS)"));
    act_textures_->setCheckable(true);
    connect(act_textures_, &QAction::triggered, this, [this](bool on) { set_custom_textures(on); });
    act_textures_dir_ = view->addAction(T("Abrir carpeta de texturas de este juego"));
    connect(act_textures_dir_, &QAction::triggered, this, &MainWindow::open_textures_folder);
}

void MainWindow::sync_extra_menus() {
    if (!act_per_game_) return;
    bool active = session_.active();
    bool ds = active && session_.core_name() == "melonDS";
    bool stereo = active && session_.has_option(kStereoKey);
    act_per_game_->setEnabled(active);
    { QSignalBlocker b(act_per_game_); act_per_game_->setChecked(per_game_active()); }
    act_gba_->setEnabled(ds);
    act_cia_->setEnabled(!active || session_.supports_cia());
    if (session_.supports_rooms()) { if (!room_timer_.isActive()) room_timer_.start(400); }
    else if (room_timer_.isActive()) { room_timer_.stop(); poll_room(); }
    amiibo_menu_->setEnabled(session_.supports_amiibo());
    saves_menu_->setEnabled(active);
    stereo_menu_->setEnabled(stereo);
    if (stereo) {
        std::string mode = session_.option(kStereoKey);
        for (QAction* a : stereo_group_->actions()) a->setChecked(a->data().toString().toStdString() == mode);
        int depth = std::atoi(session_.option(kDepthKey).c_str());
        for (QAction* a : depth_group_->actions()) a->setChecked(a->data().toInt() == depth);
        depth_menu_->setEnabled(mode != "off");
    }
    bool textures = active && session_.has_option(kTexturesKey);
    act_textures_->setEnabled(textures);
    act_textures_dir_->setEnabled(textures);
    { QSignalBlocker b(act_textures_); act_textures_->setChecked(textures && session_.option(kTexturesKey) == "enabled"); }
}

// ==================================================================== Ajustes por juego

QString MainWindow::per_game_group(const QString& game) { return game_key(game) + "/ajustes"; }

bool MainWindow::per_game_active(const QString& game) const {
    return !game.isEmpty() && settings_.value(per_game_group(game) + "/activo", false).toBool();
}

std::map<std::string, std::string> MainWindow::effective_options(const std::string& core_name, const QString& game) {
    auto out = saved_options(core_name);
    if (per_game_active(game)) {
        settings_.beginGroup(per_game_group(game) + "/opciones");
        for (const QString& key : settings_.childKeys()) out[key.toStdString()] = settings_.value(key).toString().toStdString();
        settings_.endGroup();
    }
    return out;
}

void MainWindow::set_per_game(bool on) {
    if (!session_.active()) return;
    QString group = per_game_group();
    if (on) {
        // Se parte de cómo está ahora: a partir de aquí los cambios solo afectan a este juego.
        settings_.setValue(group + "/activo", true);
        for (const std::string& key : session_.env().option_order)
            settings_.setValue(group + "/opciones/" + QString::fromStdString(key), QString::fromStdString(session_.option(key)));
        settings_.setValue(group + "/filtro", session_.video.filter());
        show_message(T("Este juego guardará sus propios ajustes"), 3500);
    } else {
        settings_.remove(group);
        // Volver a los ajustes generales (el motor gráfico no se toca con el juego en marcha).
        auto general = saved_options(session_.core_name());
        for (const auto& [key, info] : session_.env().option_info) {
            if (key == kGraphicsApiKey) continue;
            auto it = general.find(key);
            std::string value = it != general.end() ? it->second : (info.values.empty() ? "" : info.values[0]);
            if (!value.empty() && value != session_.option(key)) session_.set_option(key, value);
        }
        int filter = std::clamp(settings_.value("imagen/filtro", 0).toInt(), 0, Video::FilterCount - 1);
        filter_group_->actions()[filter]->setChecked(true);
        session_.video.set_filter(filter);
        show_message(T("Este juego vuelve a usar los ajustes generales"), 3500);
    }
    sync_view_menu();
    sync_extra_menus();
    render_requested();
}

void MainWindow::add_launch_extras(const std::string& core_name, std::map<std::string, std::string>& options) {
    if (core_name == "melonDS") {
        QString gba = settings_.value(game_key(current_game_) + "/gba").toString();
        if (!opts_.gba.isEmpty()) gba = opts_.gba; // pruebas
        if (!gba.isEmpty() && QFileInfo::exists(gba)) options[kGbaVar] = QDir::toNativeSeparators(gba).toUtf8().toStdString();
        options["maxds_jugador"] = std::to_string(opts_.player); // multijugador local: su partida y su MAC
        if (!opts_.test_lan.isEmpty() && opts_.test_lan != "buscar") lan_request_ = opts_.test_lan == "crear" ? "crear\tPC\tPrueba" : "unirse\t" + opts_.test_lan + "\tPC";
        if (!lan_request_.isEmpty()) options["maxds_lan"] = lan_request_.toStdString();
        QString dns = opts_.dns;
        if (dns.isEmpty() && opts_.frames <= 0) dns = settings_.value(kOnlineKey).toString();
        if (valid_dns(dns)) options["maxds_dns"] = dns.toStdString();
    }
}

void MainWindow::after_launch_extras() {
    start_lan_watch();
    // Filtro: el del juego si tiene ajustes propios; si no, el general (salvo en pruebas).
    if (opts_.filter < 0) {
        int filter = settings_.value("imagen/filtro", 0).toInt();
        if (per_game_active()) filter = settings_.value(per_game_group() + "/filtro", filter).toInt();
        filter = std::clamp(filter, 0, Video::FilterCount - 1);
        filter_group_->actions()[filter]->setChecked(true);
        session_.video.set_filter(filter);
    }
    // Copia de seguridad automática de la partida, como mucho una vez al día por juego.
    if (opts_.frames <= 0) {
        QString key = game_key(current_game_) + "/ultimo_respaldo";
        QDateTime last = settings_.value(key).toDateTime();
        if (!last.isValid() || last.secsTo(QDateTime::currentDateTime()) > 20 * 3600) {
            QString error;
            if (make_backup(true, error)) settings_.setValue(key, QDateTime::currentDateTime());
        }
    }
    sync_extra_menus();
}

bool MainWindow::reopen_game(const QString& why) {
    if (!session_.active() || current_game_.isEmpty()) return false;
    auto answer = QMessageBox::question(this, T("Volver a abrir el juego"),
        why + T("\n\n¿Reiniciar el juego ahora? Lo que no hayas guardado dentro del juego se perderá."));
    if (answer != QMessageBox::Yes) return false;
    return launch(current_game_);
}

// ==================================================================== Internet de DS

void MainWindow::build_multiplayer_menu(QMenu* menu) {
    // 3DS, con el mismo orden que Citra
    menu->addSection(T("3DS"));
    act_room_create_ = add_action(menu, T("&Crear sala…"), QKeySequence("Ctrl+N"), nullptr);
    connect(act_room_create_, &QAction::triggered, this, [this] { open_rooms(RoomsDialog::Create); });
    act_room_browse_ = add_action(menu, T("&Buscar salas públicas…"), {}, nullptr);
    connect(act_room_browse_, &QAction::triggered, this, [this] { open_rooms(RoomsDialog::Join); rooms_->browse(); });
    act_room_join_ = add_action(menu, T("Conexión &directa a una sala…"), QKeySequence("Ctrl+Shift+N"), nullptr);
    connect(act_room_join_, &QAction::triggered, this, [this] { open_rooms(RoomsDialog::Join); });
    menu->addSeparator();
    act_room_show_ = add_action(menu, T("&Ver la sala actual"), QKeySequence("Ctrl+M"), nullptr);
    connect(act_room_show_, &QAction::triggered, this, [this] { open_rooms(RoomsDialog::Join); });
    act_room_leave_ = add_action(menu, T("&Salir de la sala"), QKeySequence("Ctrl+L"), nullptr);
    connect(act_room_leave_, &QAction::triggered, this, [this] {
        session_.room_leave();
        poll_room();
        show_message(T("Has salido de la sala"));
    });
    connect(&room_timer_, &QTimer::timeout, this, &MainWindow::poll_room);
    menu->addSection(T("DS"));
    add_action(menu, T("Abrir otro &jugador (inalámbrico local de DS)…"), {}, &MainWindow::open_player_window);
    add_action(menu, T("Jugar con un &móvil u otro PC (misma Wi-Fi)…"), {}, &MainWindow::open_lan);
    act_lan_leave_ = add_action(menu, T("Salir de la partida por &Wi-Fi"), {}, nullptr);
    act_lan_leave_->setEnabled(false);
    connect(act_lan_leave_, &QAction::triggered, this, [this] { session_.lan_leave(); poll_lan(); });
    connect(&lan_timer_, &QTimer::timeout, this, &MainWindow::poll_lan);
    build_online_menu(menu);
    sync_room_menu();
}

void MainWindow::sync_room_menu() {
    const bool outside = room_state_ == RoomStatus::Outside, inside = room_state_ == RoomStatus::Inside;
    act_room_create_->setEnabled(outside);
    act_room_join_->setEnabled(outside);
    act_room_browse_->setEnabled(outside);
    act_room_show_->setEnabled(inside);
    act_room_leave_->setEnabled(inside);
}

void MainWindow::build_online_menu(QMenu* parent) {
    QMenu* menu = parent->addMenu(T("I&nternet de DS (online)"));
    online_group_ = new QActionGroup(this);
    auto add = [&](const QString& name, const QString& dns) {
        QAction* a = menu->addAction(name);
        a->setCheckable(true);
        a->setData(dns);
        online_group_->addAction(a);
        connect(a, &QAction::triggered, this, [this, dns] { set_online_server(dns); });
    };
    add(T("Apagado"), "");
    menu->addSeparator();
    for (const OnlineServer& s : kOnlineServers) add(T(s.name), s.dns);
    QAction* other = menu->addAction(T("&Otro servidor (DNS)…"));
    other->setCheckable(true);
    other->setData("otro");
    online_group_->addAction(other);
    connect(other, &QAction::triggered, this, [this] {
        QString dns = settings_.value(kOnlineKey).toString();
        while (true) {
            bool ok = false;
            dns = QInputDialog::getText(this, T("Internet de DS"),
                                        T("Dirección DNS del servidor (la da su página, por ejemplo 178.62.43.212):"),
                                        QLineEdit::Normal, dns, &ok).trimmed();
            if (!ok) return sync_online_menu();
            if (valid_dns(dns)) return set_online_server(dns);
            QMessageBox::warning(this, T("Internet de DS"), T("Esa dirección no es válida. Son cuatro números separados por puntos."));
        }
    });
    menu->addSeparator();
    connect(menu->addAction(T("¿Cómo se usa?")), &QAction::triggered, this, [this] {
        QMessageBox::information(this, T("Internet de DS"), T(
            "Los servidores de Nintendo cerraron en 2014. Estos son servidores hechos por fans, gratuitos y ajenos a "
            "larpDs+ y a Nintendo: lo que funciona en cada juego depende de ellos.<br><br>"
            "1. Elige un servidor y abre (o reinicia) el juego.<br>"
            "2. Entra en la opción de internet del juego (Conexión Wi-Fi de Nintendo, CWF). La conexión ya está "
            "configurada: no hay que buscar ninguna red.<br><br>"
            "La primera vez el juego puede pedir que guardes un identificador nuevo: acepta. Los códigos de amigo quedan "
            "unidos a este PC; si copias tu partida a otro, copia también la carpeta «system».<br><br>"
            "Mientras juegues en línea no uses el avance rápido, el rebobinado ni los estados guardados: se corta la conexión."));
    });
    sync_online_menu();
}

void MainWindow::sync_online_menu() {
    const QString dns = settings_.value(kOnlineKey).toString();
    for (QAction* a : online_group_->actions())
        if (a->data().toString() == dns) return a->setChecked(true);
    online_group_->actions().last()->setChecked(true);
}

void MainWindow::set_online_server(const QString& dns) {
    const bool changed = settings_.value(kOnlineKey).toString() != dns;
    settings_.setValue(kOnlineKey, dns);
    sync_online_menu();
    if (!changed || !session_.active() || session_.core_name() != "melonDS") return;
    if (!reopen_game(T("El cambio de internet se aplica al abrir el juego.")) && session_.active())
        show_message(T("Se aplicará la próxima vez que abras el juego"), 3500);
}

// ==================================================================== Salas de 3DS

void MainWindow::open_rooms(int page) {
    if (!rooms_) {
        rooms_ = new RoomsDialog(settings_, this);
        rooms_->host = [this](const QString& nick, const QString& name, int port, const QString& password, int slots_total) {
            return session_.room_host(nick.toStdString(), name.toStdString(), port, password.toStdString(), slots_total);
        };
        rooms_->join = [this](const QString& nick, const QString& address, int port, const QString& password) {
            return session_.room_join(nick.toStdString(), address.toStdString(), port, password.toStdString());
        };
        rooms_->leave = [this] { session_.room_leave(); poll_room(); };
        rooms_->say = [this](const QString& text) { session_.room_say(text.toStdString()); };
    }
    rooms_->set_page(RoomsDialog::Page(page));
    poll_room();
    rooms_->show(); // no bloquea: el juego sigue mientras se crea la sala o se habla
    rooms_->raise();
    rooms_->activateWindow();
}

void MainWindow::poll_room() {
    const bool ready = session_.supports_rooms();
    const RoomStatus status = RoomStatus::parse(ready ? QString::fromStdString(session_.room_poll()) : QString());
    const bool was_inside = room_state_ == RoomStatus::Inside;
    room_state_ = status.state;
    sync_room_menu();
    if (room_state_ == RoomStatus::Inside && !was_inside) rewind_.clear();
    if (rooms_) rooms_->update_status(status, ready);
    if (ready && (!rooms_ || !rooms_->isVisible())) {
        if (!status.error.isEmpty()) show_message(status.error, 5000);
        else if (!status.messages.isEmpty()) show_message(status.messages.last(), 4000);
    }
}

// ==================================================================== Ranura GBA

void MainWindow::choose_gba_cart() {
    if (!session_.active() || session_.core_name() != "melonDS") return;
    QString key = game_key(current_game_) + "/gba";
    QString current = settings_.value(key).toString();
    QMessageBox box(this);
    box.setWindowTitle(T("Ranura GBA"));
    box.setText(current.isEmpty() ? T("La ranura de GBA está vacía.")
                                  : T("En la ranura de GBA está:\n") + QFileInfo(current).fileName());
    box.setInformativeText(T("Algunos juegos de DS usan un juego de GBA en la segunda ranura: por ejemplo, "
                           "Pokémon Diamante, Perla y Platino traen Pokémon de Rubí, Zafiro, Esmeralda, "
                           "Rojo Fuego y Verde Hoja.\nLa partida del juego de GBA se guarda en saves\\GBA."));
    QPushButton* choose = box.addButton(T("Elegir juego de GBA…"), QMessageBox::AcceptRole);
    QPushButton* empty = current.isEmpty() ? nullptr : box.addButton(T("Vaciar ranura"), QMessageBox::DestructiveRole);
    box.addButton(T("Cancelar"), QMessageBox::RejectRole);
    box.exec();
    if (box.clickedButton() == choose) {
        QString start = current.isEmpty() ? games_folder() : QFileInfo(current).absolutePath();
        QString path = QFileDialog::getOpenFileName(this, T("Juego de GBA"), start, T("Juegos de GBA (*.gba);;Todos (*)"));
        if (path.isEmpty()) return;
        settings_.setValue(key, QDir::toNativeSeparators(path));
        reopen_game(T("Juego de GBA elegido: ") + QFileInfo(path).fileName() + T(".\nSe usará al volver a abrir el juego."));
    } else if (empty && box.clickedButton() == empty) {
        settings_.remove(key);
        reopen_game(T("Ranura de GBA vaciada. Se notará al volver a abrir el juego."));
    }
}

// ==================================================================== Instalar .cia (3DS)

QStringList MainWindow::choose_cia_files() {
    QStringList files = QFileDialog::getOpenFileNames(this, T("Instalar juegos, actualizaciones o DLC"),
        settings_.value("ultima_carpeta_cia", games_folder()).toString(), "Archivos CIA (*.cia)");
    if (!files.isEmpty()) settings_.setValue("ultima_carpeta_cia", QFileInfo(files[0]).absolutePath());
    return files;
}

void MainWindow::install_cia() {
    if (!session_.active()) { // desde la biblioteca
        const int idx = core_for_file(cores_, "x.app");
        if (idx < 0) QMessageBox::warning(this, T("Instalar .cia"), T("Falta el núcleo de 3DS en la carpeta cores."));
        else install_cia_from_library(QString(), cores_[idx]);
        return;
    }
    if (!session_.supports_cia()) return;
    QStringList files = choose_cia_files();
    if (files.isEmpty()) return;
    bool was_paused = paused_;
    if (!paused_) toggle_pause();
    QStringList report;
    int installed = install_cia_files(files, report);
    // Un juego no afecta al que está abierto: no hace falta reiniciarlo.
    if (installed > 0 && installed_extras_ == 0) {
        QMessageBox::information(this, T("Instalar .cia"), report.join("\n") + T("\n\nLo encontrarás en la biblioteca."));
    } else if (installed > 0 && reopen_game(report.join("\n") + T("\n\nPara usar lo instalado hay que volver a abrir el juego.")))
        return;
    if (installed == 0) QMessageBox::warning(this, T("Instalar .cia"), report.join("\n"));
    if (!was_paused && paused_) toggle_pause();
}

// Número del título de un .cia: "00040000…" juego, "0004000E…" actualización, "0004008C…" DLC.
static QString cia_title_id(const QString& file) {
    QFile in(file);
    if (!in.open(QIODevice::ReadOnly)) return {};
    const QByteArray h = in.read(0x20);
    if (h.size() < 0x20) return {};
    auto u32 = [&](int at) { return qint64(qFromLittleEndian<quint32>(h.constData() + at)); };
    auto pad = [](qint64 n) { return (n + 63) & ~qint64(63); };
    const qint64 tmd = pad(u32(0)) + pad(u32(8)) + pad(u32(12)); // cabecera, certificados y ticket
    if (!in.seek(tmd)) return {};
    const QByteArray type = in.read(4);
    if (type.size() < 4) return {};
    const int kind = uchar(type[3]) % 3; // RSA-4096, RSA-2048 o ECDSA: cambia el tamaño de la firma
    if (!in.seek(tmd + (kind == 0 ? 0x240 : kind == 1 ? 0x140 : 0x80) + 0x4C)) return {};
    return QString::fromLatin1(in.read(8).toHex().toUpper());
}

int MainWindow::install_cia_files(const QStringList& files, QStringList& report) {
    int installed = 0;
    installed_games_.clear();
    installed_extras_ = 0;
    for (const QString& file : files) {
        QProgressDialog progress(T("Instalando ") + QFileInfo(file).fileName() + T("…\nPuede tardar un poco."), QString(), 0, 0, this);
        progress.setWindowTitle(T("Instalar .cia"));
        progress.setWindowModality(Qt::WindowModal);
        progress.setMinimumDuration(0);
        progress.show();
        std::atomic<bool> done{false};
        int status = -1;
        std::string path = QDir::toNativeSeparators(file).toUtf8().toStdString();
        std::thread worker([&] { status = session_.install_cia(path); done = true; });
        while (!done) {
            QApplication::processEvents(QEventLoop::AllEvents, 30);
            std::this_thread::sleep_for(std::chrono::milliseconds(15));
        }
        worker.join();
        progress.close();
        QString result;
        switch (status) {
        case 0: {
            ++installed;
            const QString id = cia_title_id(file);
            if (id.startsWith("00040000")) { installed_games_ << id; result = T("juego instalado"); }
            else { ++installed_extras_; result = id.startsWith("0004000E") ? T("actualización instalada") : id.startsWith("0004008C") ? T("DLC instalado") : T("instalado"); }
            break;
        }
        case 1: case 2: result = T("no se pudo abrir el archivo"); break;
        case 5: result = T("está cifrado: solo se pueden instalar .cia descifrados"); break;
        case 4: result = T("no es un .cia válido"); break;
        case 3: result = T("la instalación se canceló; suele pasar si el contenido del .cia está cifrado"); break;
        default: result = QString(T("no se pudo instalar (código %1)")).arg(status); break;
        }
        report << QFileInfo(file).fileName() + ": " + result;
        std::printf("CIA %s -> %d\n", path.c_str(), status);
    }
    return installed;
}

// ==================================================================== Amiibo (3DS)

void MainWindow::insert_amiibo() {
    if (!session_.supports_amiibo()) return;
    QString path = QFileDialog::getOpenFileName(this, T("Poner amiibo"),
        settings_.value("ultima_carpeta_amiibo", base_dir_).toString(),
        T("Amiibo (*.bin *.amiibo *.nfc);;Todos (*)"));
    if (path.isEmpty()) return;
    settings_.setValue("ultima_carpeta_amiibo", QFileInfo(path).absolutePath());
    if (session_.load_amiibo(QDir::toNativeSeparators(path).toUtf8().toStdString()))
        show_message(T("Amiibo puesto: ") + QFileInfo(path).completeBaseName(), 3500);
    else
        QMessageBox::warning(this, T("Amiibo"), T("No se pudo poner el amiibo ") + QFileInfo(path).fileName() + T(".\n\n"
                             "Ponlo cuando el juego lo pida (en la pantalla donde te dice que acerques el amiibo). "
                             "El archivo tiene que ser un volcado de amiibo (.bin de 540 bytes)."));
}

// ==================================================================== 3D y texturas (3DS)

void MainWindow::set_stereo(const QString& mode) {
    if (!session_.has_option(kStereoKey)) return;
    session_.set_option(kStereoKey, mode.toStdString());
    store_option(kStereoKey, mode.toStdString());
    // Con profundidad 0 no se nota nada: al encenderlo se pone una intermedia.
    if (mode != "off" && std::atoi(session_.option(kDepthKey).c_str()) == 0) {
        session_.set_option(kDepthKey, "50");
        store_option(kDepthKey, "50");
    }
    for (QAction* a : stereo_group_->actions())
        if (a->data().toString() == mode) show_message("3D: " + a->text());
    sync_extra_menus();
}

void MainWindow::set_stereo_depth(int depth) {
    if (!session_.has_option(kDepthKey)) return;
    session_.set_option(kDepthKey, std::to_string(depth));
    store_option(kDepthKey, std::to_string(depth));
    show_message(QString(T("Profundidad del 3D: %1 %")).arg(depth));
    sync_extra_menus();
}

void MainWindow::set_custom_textures(bool on) {
    if (!session_.has_option(kTexturesKey)) return;
    const char* value = on ? "enabled" : "disabled";
    session_.set_option(kTexturesKey, value);
    store_option(kTexturesKey, value);
    if (on) reopen_game(T("Texturas HD activadas. Pon el pack de texturas en la carpeta de texturas del juego "
                        "(Ver → Abrir carpeta de texturas de este juego).\nSe cargan al volver a abrir el juego."));
    else show_message(T("Texturas HD desactivadas"));
}

QString MainWindow::textures_folder() const {
    RomInfo info;
    read_rom_info(session_.game_path(), info); // el juego cargado (descomprimido si venía en .zip)
    QString root = QString::fromStdString(session_.save_dir) + "Azahar/load/textures/";
    return info.title_id ? root + hex_id(info.title_id, 16).toUpper() : root;
}

void MainWindow::open_textures_folder() {
    QString dir = textures_folder();
    QDir().mkpath(dir);
    if (dir.endsWith("/textures/"))
        show_message(T("No se pudo leer el identificador del juego: pon el pack en la carpeta con su número de juego"), 5000);
    QDesktopServices::openUrl(QUrl::fromLocalFile(dir));
}

// ==================================================================== Partidas guardadas

// Carpeta "data" con la partida de un juego de 3DS.
static QString save_folder_3ds(const QString& saves, quint64 title_id) {
    const QString zeros(32, '0');
    return saves + "Azahar/sdmc/Nintendo 3DS/" + zeros + "/" + zeros + "/title/" +
           hex_id(title_id >> 32, 8) + "/" + hex_id(title_id & 0xFFFFFFFFu, 8) + "/data";
}

QString MainWindow::library_save(const QString& path) {
    QString saves = QString::fromStdString(session_.save_dir);
    int idx = core_index(QDir::toNativeSeparators(path));
    QString location;
    if (idx >= 0 && cores_[idx].console == "3DS") {
        quint64 id = rom_data(path).title_id;
        if (!id) return {};
        location = save_folder_3ds(saves, id);
        // Los archivos de la partida están una carpeta más adentro.
        if (QFileInfo::exists(location + "/00000001")) location += "/00000001";
    } else {
        location = saves + game_file_stem(path) +
                   (opts_.player > 1 ? QString(" (jugador %1)").arg(opts_.player) : QString()) + ".sav";
    }
    return QFileInfo::exists(location) ? location : QString();
}

QString MainWindow::save_location() const {
    QString saves = QString::fromStdString(session_.save_dir);
    if (session_.core_name() == "melonDS")
        return saves + game_file_stem(current_game_) +
               (opts_.player > 1 ? QString(" (jugador %1)").arg(opts_.player) : QString()) + ".sav";
    RomInfo info;
    read_rom_info(session_.game_path(), info); // el juego cargado (descomprimido si venía en .zip)
    if (!info.title_id) return {};
    return save_folder_3ds(saves, info.title_id);
}

QString MainWindow::backups_dir() const {
    QString name = game_file_stem(current_game_);
    name.replace(QRegularExpression("[<>:\"/\\\\|?*]"), "_");
    return base_dir_ + "respaldos/" + name + "/";
}

bool MainWindow::make_backup(bool automatic, QString& error) {
    QString src = save_location();
    if (src.isEmpty() || !QFileInfo::exists(src)) { error = T("Este juego todavía no tiene partida guardada."); return false; }
    QString dir = backups_dir();
    QString target = dir + QDateTime::currentDateTime().toString("yyyy-MM-dd HH-mm-ss") + (automatic ? " (auto)" : "");
    if (!copy_path(src, target)) { error = T("No se pudo copiar la partida a ") + QDir::toNativeSeparators(target); return false; }
    // Se guardan las 10 copias automáticas más recientes; las manuales nunca se borran.
    QStringList autos = QDir(dir).entryList({"* (auto)"}, QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name | QDir::Reversed);
    for (int i = 10; i < autos.size(); ++i) QDir(dir + autos[i]).removeRecursively();
    std::printf("Copia de la partida en %s\n", QDir::toNativeSeparators(target).toUtf8().constData());
    return true;
}

void MainWindow::backup_now() {
    QString error;
    if (make_backup(false, error)) show_message(T("Copia de seguridad hecha (Archivo → Partida guardada → Abrir carpeta de copias)"), 4000);
    else QMessageBox::warning(this, T("Copia de seguridad"), error);
}

void MainWindow::open_saves_folder() {
    QString dir = backups_dir();
    QDir().mkpath(dir);
    QDesktopServices::openUrl(QUrl::fromLocalFile(dir));
}

// Cierra el juego, reemplaza la partida con `replace` (recibe la ruta de la partida) y lo vuelve a abrir.
static bool replace_save_with_game_closed(MainWindow* w, const QString& location, const std::function<bool(const QString&)>& replace,
                                          const std::function<void()>& close, const std::function<void()>& reopen) {
    close();
    bool ok = replace(location);
    reopen();
    (void)w;
    return ok;
}

void MainWindow::restore_backup() {
    QString dir = backups_dir();
    QStringList copies = QDir(dir).entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name | QDir::Reversed);
    if (copies.isEmpty()) { QMessageBox::information(this, T("Restaurar copia"), T("Este juego todavía no tiene copias de seguridad.")); return; }
    bool ok = false;
    QString choice = QInputDialog::getItem(this, T("Restaurar copia"), T("Copia de la partida a restaurar:"), copies, 0, false, &ok);
    if (!ok || choice.isEmpty()) return;
    if (QMessageBox::question(this, T("Restaurar copia"),
            T("Tu partida actual se cambiará por la copia del ") + choice + T(".\n"
            "Antes se hace una copia de la partida actual, y el juego se volverá a abrir.\n\n¿Continuar?")) != QMessageBox::Yes)
        return;
    QString error;
    QString location = save_location();
    if (QFileInfo::exists(location) && !make_backup(false, error)) { QMessageBox::warning(this, T("Restaurar copia"), error); return; }
    QString game = current_game_;
    QString source = dir + choice + "/" + QFileInfo(location).fileName();
    bool done = replace_save_with_game_closed(this, location,
        [&](const QString& loc) {
            if (QFileInfo(source).isDir()) { QDir(loc).removeRecursively(); return copy_dir(source, loc); }
            QFile::remove(loc);
            return QFile::copy(source, loc);
        },
        [&] { back_to_library(); }, [&] { launch(game); });
    show_message(done ? T("Copia restaurada") : T("No se pudo restaurar la copia"), 4000);
}

void MainWindow::import_save() {
    if (!session_.active()) return;
    bool ds = session_.core_name() == "melonDS";
    QString location = save_location();
    if (location.isEmpty()) { QMessageBox::warning(this, T("Importar partida"), T("No se pudo leer el identificador del juego.")); return; }
    QString source;
    if (ds) {
        source = QFileDialog::getOpenFileName(this, T("Importar partida de DS"), base_dir_,
                                              T("Partidas de DS (*.sav *.dsv *.srm *.bin);;Todos (*)"));
    } else {
        source = QFileDialog::getExistingDirectory(this, T("Carpeta con la partida de 3DS (los archivos de la partida, p. ej. de JKSM o Citra)"), base_dir_);
    }
    if (source.isEmpty()) return;
    if (QMessageBox::question(this, T("Importar partida"),
            T("Tu partida de ") + playing_title_ + T(" se cambiará por la de\n") + QDir::toNativeSeparators(source) + T(".\n"
            "Antes se hace una copia de seguridad de la actual, y el juego se volverá a abrir.\n\n¿Continuar?")) != QMessageBox::Yes)
        return;
    QString error;
    if (QFileInfo::exists(location) && !make_backup(false, error)) { QMessageBox::warning(this, T("Importar partida"), error); return; }
    QString game = current_game_;
    bool done = replace_save_with_game_closed(this, location,
        [&](const QString& loc) {
            if (!ds) { QDir(loc).removeRecursively(); return copy_dir(source, loc); }
            QFile in(source);
            if (!in.open(QIODevice::ReadOnly)) return false;
            QByteArray data = strip_desmume_footer(in.readAll());
            QDir().mkpath(QFileInfo(loc).absolutePath());
            QFile out(loc);
            return out.open(QIODevice::WriteOnly) && out.write(data) == data.size();
        },
        [&] { back_to_library(); }, [&] { launch(game); });
    show_message(done ? T("Partida importada") : T("No se pudo importar la partida"), 4000);
}

void MainWindow::export_save() {
    QString location = save_location();
    if (location.isEmpty() || !QFileInfo::exists(location)) {
        QMessageBox::information(this, T("Exportar partida"), T("Este juego todavía no tiene partida guardada."));
        return;
    }
    QString name = game_file_stem(current_game_);
    bool ok;
    if (QFileInfo(location).isDir()) {
        QString dir = QFileDialog::getExistingDirectory(this, T("Exportar partida a la carpeta…"), base_dir_);
        if (dir.isEmpty()) return;
        ok = copy_dir(location, dir + "/" + name + T(" (partida)"));
    } else {
        QString path = QFileDialog::getSaveFileName(this, T("Exportar partida"), base_dir_ + name + ".sav", T("Partidas de DS (*.sav)"));
        if (path.isEmpty()) return;
        QFile::remove(path);
        ok = QFile::copy(location, path);
    }
    show_message(ok ? T("Partida exportada") : T("No se pudo exportar la partida"), 3500);
}

// ==================================================================== Menú de un juego (biblioteca)

void MainWindow::run_game_action(const QString& path, GameAction action) {
    const QString native = QDir::toNativeSeparators(path);
    auto open_dir = [](const QString& dir) {
        QDir().mkpath(dir);
        QDesktopServices::openUrl(QUrl::fromLocalFile(dir));
    };
    switch (action) {
    case GameAction::Settings:
    case GameAction::Cheats:
    case GameAction::InstallCia: {
        int idx = core_index(native);
        if (idx < 0) {
            QMessageBox::warning(this, "larpDs+",
                                 QString(T("No hay ningún núcleo para los archivos .%1")).arg(QFileInfo(path).suffix()));
            return;
        }
        const CoreInfo core = cores_[idx];
        if (action == GameAction::Settings) edit_game_settings(native, core);
        else if (action == GameAction::Cheats) edit_game_cheats(native, core);
        else install_cia_from_library(native, core);
        break;
    }
    case GameAction::OpenSaves: {
        QString location = library_save(path);
        if (location.isEmpty())
            QMessageBox::information(this, "larpDs+", T("Este juego todavía no tiene partida guardada."));
        else if (QFileInfo(location).isDir())
            open_dir(location);
        else // DS: la carpeta con su .sav ya señalado
            QProcess::startDetached("explorer.exe", {"/select,", QDir::toNativeSeparators(location)});
        break;
    }
    case GameAction::OpenAllSaves:
        open_dir(QString::fromStdString(session_.save_dir));
        break;
    case GameAction::OpenBackups: {
        QString name = game_file_stem(native);
        name.replace(QRegularExpression("[<>:\"/\\\\|?*]"), "_");
        open_dir(base_dir_ + "respaldos/" + name + "/");
        break;
    }
    case GameAction::Shortcut:
        create_shortcut(native);
        break;
    case GameAction::CopyId: {
        QString code = rom_data(path).code;
        if (code.isEmpty()) {
            QMessageBox::information(this, "larpDs+", T("Este juego no trae un identificador."));
            return;
        }
        QGuiApplication::clipboard()->setText(code);
        QMessageBox::information(this, "larpDs+", T("ID copiado: ") + code);
        break;
    }
    case GameAction::Uninstall:
        uninstall_game(path);
        break;
    case GameAction::Remove: {
        if (QMessageBox::question(this, T("Quitar de la biblioteca"),
                T("El juego dejará de aparecer en la biblioteca. No se borra ningún archivo ni partida.\n\n¿Continuar?")) != QMessageBox::Yes)
            return;
        QStringList hidden = settings_.value("biblioteca/ocultos").toStringList();
        hidden << game_key(path);
        settings_.setValue("biblioteca/ocultos", hidden);
        refresh_library();
        break;
    }
    }
}

// Ventana de propiedades como la de Citra, para DS y 3DS. Solo se guarda lo que el juego cambia;
// lo demás sigue a la configuración global.
void MainWindow::edit_game_properties(const QString& path, const CoreInfo& core) {
    EmuSession::OptionList global;
    std::string error;
    if (!session_.read_options(core.path, saved_options(core.name), global, error)) {
        QMessageBox::warning(this, T("Ajustes de este juego"), QString::fromStdString(error));
        return;
    }
    const QString group = per_game_group(path);
    const std::string filter_key = GameProperties::kFilterKey;
    std::map<std::string, std::string> own;
    if (per_game_active(path)) {
        settings_.beginGroup(group + "/opciones");
        for (const QString& key : settings_.childKeys())
            if (global.info.count(key.toStdString())) own[key.toStdString()] = settings_.value(key).toString().toStdString();
        settings_.endGroup();
        const bool snapshot = own.size() >= global.order.size();
        if (settings_.contains(group + "/filtro")) own[filter_key] = settings_.value(group + "/filtro").toString().toStdString();
        // "Ajustes propios para este juego" (menú Sistema) copia todas las opciones: las que son iguales
        // a las globales no son cambios del usuario.
        if (snapshot) {
            auto general = global.values;
            general[filter_key] = settings_.value("imagen/filtro", 0).toString().toStdString();
            std::erase_if(own, [&](const auto& kv) { return general[kv.first] == kv.second; });
        }
    }
    CoreOption filter;
    for (int i = 0; i < Video::FilterCount; ++i) filter.values.push_back(std::to_string(i));
    global.info[filter_key] = filter;
    global.values[filter_key] = std::to_string(std::clamp(settings_.value("imagen/filtro", 0).toInt(), 0, Video::FilterCount - 1));

    const RomCache& rom = rom_data(path);
    GameProperties::Info info;
    info.icon = rom.icon;
    info.name = display_title(path);
    info.console = QString::fromStdString(core.console);
    info.id = info.console == "DS" ? rom.code : rom.title_id ? QString("%1").arg(rom.title_id, 16, 16, QChar('0')).toUpper() : QString();
    if (info.id.isEmpty()) info.id = "-";
    QString file = path;
    if (Archive::is_archive(path)) {
        Archive::Entry entry;
        if (Archive::find_game(path, [this](const QString& n) { return core_for_file(cores_, n.toStdString()) >= 0; }, entry)) file = entry.name;
    }
    const QString ext = QFileInfo(file).suffix().toLower();
    info.format = ext == "3ds" || ext == "cci" ? "NCSD" : ext == "cxi" || ext == "app" ? "NCCH" : ext.toUpper();
    if (file != path) info.format += " (" + QFileInfo(path).suffix().toLower() + ")";
    info.size = QLocale().formattedDataSize(QFileInfo(path).size(), 1);
    info.path = path;
    const GameVersions versions = game_versions(path, info.console == "DS");
    info.version = versions.game.isEmpty() ? "-" : versions.game;
    info.update = versions.update.isEmpty() ? QString(T("No instalada")) : versions.update;
    info.dlc = versions.dlc.isEmpty() ? QString(T("No instalado")) : versions.dlc;

    const QString cheats_file = cheats_path(path);
    const QList<CheatEntry> cheats = read_cheat_file(cheats_file);
    GameProperties dialog(info, global, own, cheats, this);
    if (!opts_.properties_capture.isEmpty()) { // pruebas
        dialog.show();
        for (int i = 0; i < dialog.tabs()->count(); ++i) {
            dialog.tabs()->setCurrentIndex(i);
            QApplication::processEvents();
            QString png = opts_.properties_capture;
            png.replace(".png", QString("_%1.png").arg(i + 1));
            std::printf("Captura %s: %s\n", dialog.grab().save(png) ? "guardada" : "FALLÓ", png.toUtf8().constData());
        }
        return;
    }
    if (dialog.exec() != QDialog::Accepted) return;

    own = dialog.own_options();
    settings_.remove(group);
    if (!own.empty()) {
        settings_.setValue(group + "/activo", true);
        for (const auto& [key, value] : own)
            settings_.setValue(group + (key == filter_key ? QString("/filtro") : "/opciones/" + QString::fromStdString(key)),
                               QString::fromStdString(value));
    }
    if (dialog.cheats() != cheats && !write_cheat_file(cheats_file, dialog.cheats()))
        QMessageBox::warning(this, T("Trucos"), T("No se pudo guardar el archivo de trucos:\n") + cheats_file);
}

void MainWindow::edit_game_settings(const QString& path, const CoreInfo& core) {
    if (core.name == "Azahar" || core.name == "melonDS") { edit_game_properties(path, core); return; }
    // Otros núcleos: lista sencilla con las opciones que tengan.
    EmuSession::OptionList options;
    std::string error;
    if (!session_.read_options(core.path, effective_options(core.name, path), options, error)) {
        QMessageBox::warning(this, T("Ajustes de este juego"), QString::fromStdString(error));
        return;
    }
    const bool own = per_game_active(path);
    const auto before = options.values;
    bool reset = false;
    if (!edit_options(QString(T("Ajustes de %1")).arg(display_title(path)),
                      own ? T("Este juego tiene sus propios ajustes: lo que cambies aquí no afecta a los demás.")
                          : T("Ahora usa los ajustes generales. Si cambias algo, este juego tendrá sus propios ajustes."),
                      options, own ? &reset : nullptr))
        return;
    const QString group = per_game_group(path);
    if (reset) { settings_.remove(group); return; }
    if (!own) {
        if (options.values == before) return; // sin cambios: sigue con los generales
        settings_.setValue(group + "/activo", true);
        settings_.setValue(group + "/filtro", settings_.value("imagen/filtro", 0).toInt());
    }
    for (const std::string& key : options.order)
        settings_.setValue(group + "/opciones/" + QString::fromStdString(key), QString::fromStdString(options.values[key]));
}

void MainWindow::edit_game_cheats(const QString& path, const CoreInfo& core) {
    const QString file = cheats_path(path);
    CheatsDialog dialog(read_cheat_file(file), QString::fromStdString(core.console), display_title(path), this);
    if (dialog.exec() == QDialog::Accepted && !write_cheat_file(file, dialog.cheats()))
        QMessageBox::warning(this, T("Trucos"), T("No se pudo guardar el archivo de trucos:\n") + file);
}

void MainWindow::install_cia_from_library(const QString& path, const CoreInfo& core, QStringList files) {
    if (files.isEmpty()) files = choose_cia_files();
    if (files.isEmpty()) return;
    std::string error;
    if (!session_.open_installer(core.path, effective_options(core.name, path), error)) {
        QMessageBox::warning(this, T("Instalar .cia"), QString::fromStdString(error));
        return;
    }
    QStringList report;
    int installed = install_cia_files(files, report);
    session_.close_installer();
    if (!installed_games_.isEmpty()) {
        // Si se había quitado de la biblioteca, al instalarlo otra vez vuelve a salir.
        const QStringList before = settings_.value("biblioteca/ocultos").toStringList();
        QStringList hidden = before;
        QString first;
        for (const auto& g : scan_installed(session_.save_dir, cores_)) {
            const QString app = QString::fromStdString(g.path);
            if (!installed_games_.contains(QString::fromStdString(installed_id(g.path)))) continue;
            hidden.removeAll(game_key(app));
            if (first.isEmpty()) first = app;
        }
        if (hidden != before) settings_.setValue("biblioteca/ocultos", hidden);
        refresh_library();
        if (!first.isEmpty()) library_page_->select(first);
    }
    if (opts_.frames > 0) { std::printf("%s\n", report.join("\n").toUtf8().constData()); return; } // pruebas: sin ventanas
    if (installed > 0)
        QMessageBox::information(this, T("Instalar .cia"), report.join("\n") +
            (installed_games_.isEmpty() ? T("\n\nSe usará la próxima vez que abras el juego.") : T("\n\nYa está en la biblioteca.")));
    else
        QMessageBox::warning(this, T("Instalar .cia"), report.join("\n"));
}

// Borra el juego instalado (su carpeta "content"). La partida está al lado, en "data", y no se toca.
void MainWindow::uninstall_game(const QString& path) {
    if (installed_id(path.toStdString()).empty() || session_.active()) return;
    if (QMessageBox::question(this, T("Desinstalar"),
            QString(T("Se borrará «%1» de la memoria de la 3DS emulada (%2). No se puede deshacer: para volver a jugar habrá que instalar otra vez su .cia.\n\n"
                      "Tu partida, tus trucos y el .cia original no se tocan.\n\n¿Desinstalar?"))
                .arg(display_title(path), QLocale().formattedDataSize(QFileInfo(path).size(), 1))) != QMessageBox::Yes)
        return;
    if (!QFileInfo(path).dir().removeRecursively())
        QMessageBox::warning(this, T("Desinstalar"), T("No se pudo borrar todo. Cierra otras ventanas de larpDs+ y prueba otra vez."));
    refresh_library();
}

// Acceso directo que abre larpDs+ con ese juego.
void MainWindow::create_shortcut(const QString& game) {
    bool ok = false;
#ifdef _WIN32
    QString name = display_title(game);
    name.replace(QRegularExpression("[<>:\"/\\\\|?*]"), " ");
    const QString link = QDir::toNativeSeparators(
        QStandardPaths::writableLocation(QStandardPaths::DesktopLocation) + "/" + name.simplified() + ".lnk");
    const std::wstring exe = QDir::toNativeSeparators(QCoreApplication::applicationFilePath()).toStdWString();
    const std::wstring args = (QString("\"") + game + "\"").toStdWString();
    const std::wstring dir = QDir::toNativeSeparators(QCoreApplication::applicationDirPath()).toStdWString();
    IShellLinkW* shortcut = nullptr;
    if (SUCCEEDED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_IShellLinkW,
                                   reinterpret_cast<void**>(&shortcut)))) {
        shortcut->SetPath(exe.c_str());
        shortcut->SetArguments(args.c_str());
        shortcut->SetWorkingDirectory(dir.c_str());
        IPersistFile* file = nullptr;
        if (SUCCEEDED(shortcut->QueryInterface(IID_IPersistFile, reinterpret_cast<void**>(&file)))) {
            ok = SUCCEEDED(file->Save(link.toStdWString().c_str(), TRUE));
            file->Release();
        }
        shortcut->Release();
    }
#else
    (void)game;
#endif
    if (ok) QMessageBox::information(this, "larpDs+", T("Acceso directo creado en el escritorio."));
    else QMessageBox::warning(this, "larpDs+", T("No se pudo crear el acceso directo."));
}
