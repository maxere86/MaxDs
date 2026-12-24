// larpDs+: interfaz Qt que carga núcleos libretro (melonDS, Azahar...).
//
// Uso:
//   emulador                      abre la biblioteca de juegos
//   emulador <juego>              abre el juego con el núcleo que le corresponde
//   emulador <nucleo.dll> [juego] fuerza un núcleo concreto
// Opciones:
//   --carpeta <dir>               carpeta de juegos de la biblioteca (se recuerda)
// Pruebas automáticas:
//   --frames N --screenshot archivo.png   ejecutar N fotogramas por juego, capturar y salir
//   --guardar-en N / --cargar-en N        guardar / cargar el estado tras el fotograma N
//   Varios juegos seguidos con --frames se abren uno tras otro.

#include <QApplication>
#include <QDir>
#include <QProcess>
#include <QFile>
#include <QFileInfo>
#include <QLibraryInfo>
#include <QLocale>
#include <QMessageBox>
#include <QPalette>
#include <QStyle>
#include <QSettings>
#include <QTextStream>
#include <QTranslator>
#include <SDL.h>
#include <cstdio>

#ifdef _WIN32
#include <windows.h>
#endif

#include "tr.h"
#include "crash_handler.h"
#include "main_window.h"

#ifdef _WIN32
void attach_parent_console(); // console_attach.cpp
#endif

namespace {

bool parse_args(const QStringList& args, LaunchOptions& opt) {
    QStringList positional;
    for (int i = 1; i < args.size(); ++i) {
        const QString& a = args[i];
        bool has_next = i + 1 < args.size();
        if (a == "--frames" && has_next)          opt.frames = args[++i].toLong();
        else if (a == "--screenshot" && has_next) opt.screenshot = args[++i];
        else if (a == "--carpeta" && has_next)    opt.folder = args[++i];
        else if (a == "--jugador" && has_next)    opt.player = qBound(1, args[++i].toInt(), 4);
        else if (a == "--guardar-en" && has_next) opt.save_at = args[++i].toLong();
        else if (a == "--cargar-en" && has_next)  opt.load_at = args[++i].toLong();
        else if (a == "--rebobinar-en" && has_next) opt.rewind_at = args[++i].toLong();
        else if (a == "--rebobinar-durante" && has_next) opt.rewind_ticks = args[++i].toInt();
        else if (a == "--opcion" && has_next)     opt.test_options << args[++i];
        else if (a == "--captura-config" && has_next) opt.config_capture = args[++i];
        else if (a == "--donde-partidas")         opt.list_saves = true;
        else if (a == "--captura-propiedades" && has_next) opt.properties_capture = args[++i];
        else if (a == "--filtro" && has_next)     opt.filter = args[++i].toInt();
        else if (a == "--separadas")              opt.split = true;
        else if (a == "--motor" && has_next)      opt.graphics_api = args[++i];
        else if (a == "--gba" && has_next)        opt.gba = args[++i];
        else if (a == "--soplar")                 opt.blow = true;
        else if (a == "--pulsar-b" && has_next)   opt.press_b_at = args[++i].toLong();
        else if (a == "--detener")                opt.test_stop = true;
        else if (a == "--respaldo")               opt.test_backup = true;
        else if (a == "--sofa")                   opt.couch = true;
        else if (a == "--stick-derecho")          opt.test_stick = true;
        else if (a == "--foto")                   opt.test_shot = true;
        else if (a == "--grabar")                 opt.test_record = true;
        else if (a == "--probar-actualizacion")   opt.test_update = true;
        else if (a == "--version-prueba" && has_next) opt.fake_version = args[++i];
        else if (a == "--dns" && has_next)        opt.dns = args[++i];
        else if (a == "--sala" && has_next)       opt.test_room = args[++i]; // puerto (crear) o dirección:puerto (entrar)
        else if (a == "--cerca" && has_next)      opt.test_lan = args[++i]; // "crear", "buscar" (con la ventana) o la dirección a la que unirse
        else if (a == "--avance" && has_next)     opt.test_fast = qMax(0.0, args[++i].toDouble());
        else if (a == "--menu-juego")             opt.test_menu = true;
        else if (a == "--idioma" && has_next)     ++i; // ya leído al arrancar
        else if (a == "--cia" && has_next)        opt.test_cia = args[++i];
        else if (a == "--amiibo" && has_next)     opt.test_amiibo = args[++i];
        else if (a == "-h" || a == "--help")      return false;
        else                                      positional << a;
    }
    if (!positional.isEmpty() && positional.front().endsWith(".dll", Qt::CaseInsensitive))
        opt.forced_core = positional.takeFirst();
    opt.games = positional;
    return true;
}

// La versión anterior (sin Qt) guardaba "clave=valor" con barras invertidas sin escapar,
// que QSettings leería mal. Se convierten una vez al formato nuevo.
void migrate_old_settings(const QString& path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) return;
    QString content = QString::fromUtf8(f.readAll());
    f.close();
    if (!content.startsWith("# Ajustes del emulador")) return;
    QString folder, last;
    for (const QString& line : content.split('\n')) {
        QString l = line.trimmed();
        if (l.startsWith("carpeta_juegos=")) folder = l.mid(15);
        else if (l.startsWith("ultimo_juego=")) last = l.mid(13);
    }
    QFile::remove(path);
    QSettings s(path, QSettings::IniFormat);
    if (!folder.isEmpty()) s.setValue("carpeta_juegos", folder);
    if (!last.isEmpty()) s.setValue("ultimo_juego", last);
}

} // namespace

int main(int argc, char** argv) {
#ifdef _WIN32
    attach_parent_console();
    SetConsoleOutputCP(CP_UTF8);
#endif
    install_crash_handler();
    std::setvbuf(stdout, nullptr, _IONBF, 0); // que los mensajes salgan aunque haya un cierre inesperado

    // Mandos y sonido con SDL (la ventana es de Qt).
    SDL_SetMainReady();
    if (SDL_Init(SDL_INIT_GAMECONTROLLER | SDL_INIT_EVENTS) != 0)
        std::fprintf(stderr, "SDL: %s\n", SDL_GetError());

    QApplication app(argc, argv);
    QApplication::setApplicationName("larpDs+");

    // El programa se llamaba MaxDs.exe. Los ZIP publicados llevan todavía una copia con ese nombre, porque
    // el actualizador de las versiones antiguas la busca y la abre: aquí se pasa a larpDs.exe.
    {
        const QFileInfo self(QCoreApplication::applicationFilePath());
        const QString renamed = self.dir().filePath("larpDs.exe");
        if (self.completeBaseName().compare("MaxDs", Qt::CaseInsensitive) == 0 && QFile::exists(renamed) &&
            QProcess::startDetached(renamed, app.arguments().mid(1), QDir::currentPath()))
            return 0;
    }

    // Tema oscuro para todo el programa (menús, diálogos y biblioteca).
    QApplication::setStyle("Fusion");
    QPalette dark;
    const QColor window(22, 24, 33), base(28, 31, 42), text(230, 233, 243), muted(140, 146, 165);
    dark.setColor(QPalette::Window, window);
    dark.setColor(QPalette::WindowText, text);
    dark.setColor(QPalette::Base, base);
    dark.setColor(QPalette::AlternateBase, QColor(34, 37, 50));
    dark.setColor(QPalette::ToolTipBase, QColor(40, 44, 58));
    dark.setColor(QPalette::ToolTipText, text);
    dark.setColor(QPalette::PlaceholderText, muted);
    dark.setColor(QPalette::Text, text);
    dark.setColor(QPalette::Button, QColor(38, 42, 56));
    dark.setColor(QPalette::ButtonText, text);
    dark.setColor(QPalette::BrightText, Qt::white);
    dark.setColor(QPalette::Highlight, QColor(124, 92, 255));
    dark.setColor(QPalette::HighlightedText, Qt::white);
    dark.setColor(QPalette::Link, QColor(150, 130, 255));
    dark.setColor(QPalette::Mid, QColor(50, 54, 70));
    dark.setColor(QPalette::Dark, QColor(14, 15, 21));
    for (auto role : {QPalette::WindowText, QPalette::Text, QPalette::ButtonText})
        dark.setColor(QPalette::Disabled, role, QColor(100, 104, 120));
    app.setPalette(dark);

    // Idioma: el elegido en Config -> Idioma; la primera vez, español si Windows está en español
    // y si no inglés (si está su archivo en la carpeta "idiomas").
    {
        const QString dir = QCoreApplication::applicationDirPath();
        QSettings ini(dir + "/MaxDs.ini", QSettings::IniFormat);
        QString code = ini.value("idioma").toString();
        if (code.isEmpty()) code = QLocale::system().language() == QLocale::Spanish ? "es" : "en";
        int forced = app.arguments().indexOf("--idioma"); // pruebas: sin guardarlo
        if (forced > 0 && forced + 1 < app.arguments().size()) code = app.arguments()[forced + 1];
        if (!I18n::load((dir + "/idiomas").toStdString(), code.toStdString())) I18n::load("", "es");
    }
    // Textos de Qt (botones de los diálogos) en el mismo idioma.
    QTranslator qt_translator;
    if (qt_translator.load("qtbase_" + QString::fromStdString(I18n::current()), QCoreApplication::applicationDirPath() + "/translations"))
        app.installTranslator(&qt_translator);

    LaunchOptions options;
    if (!parse_args(app.arguments(), options)) {
        std::printf("Uso: emulador [juego] [--carpeta dir]\n"
                    "     emulador <nucleo.dll> [juego]\n"
                    "Pruebas: --frames N --screenshot archivo.png --guardar-en N --cargar-en N\n");
        return 1;
    }
    {
        // Antes el programa se llamaba "emulador": sus ajustes pasan a MaxDs.ini sin perder nada.
        const QString dir = QCoreApplication::applicationDirPath();
        if (!QFile::exists(dir + "/MaxDs.ini") && QFile::exists(dir + "/emulador.ini"))
            QFile::rename(dir + "/emulador.ini", dir + "/MaxDs.ini");
    }
    migrate_old_settings(QCoreApplication::applicationDirPath() + "/MaxDs.ini");

    int result = 0;
    {
        MainWindow window(options);
        window.show();
        QString error;
        if (!window.init(error)) {
            std::fprintf(stderr, "Error: %s\n", error.toUtf8().constData());
            QMessageBox::critical(&window, QString("larpDs+"), T("No se pudo iniciar el dibujo con OpenGL:\n") + error);
            result = 1;
        } else {
            result = app.exec();
        }
    }
    SDL_Quit();
    return result;
}
