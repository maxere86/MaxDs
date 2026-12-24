// Ajustes del usuario que se editan en la ventana de Configuración y se guardan en MaxDs.ini.
#pragma once

#include <QSettings>
#include <QString>
#include <array>
#include <vector>

#include "input.h"

// Atajos que se pueden hacer con el mando (uno o dos botones a la vez).
enum Hotkey : int { HkSave, HkLoad, HkFast, HkRewind, HkPause, HkSlotNext, HkLibrary, HkCount };

struct ControlInfo {
    const char* key;   // nombre en MaxDs.ini
    const char* name;  // nombre para el usuario
};
extern const ControlInfo kControlInfo[CtlCount];
extern const ControlInfo kHotkeyInfo[HkCount];

// Opciones de DS que van al núcleo melonDS.
extern const char* const kDsBiosValues[2];
extern const char* const kDsBiosNames[2];
extern const char* const kDsLanguageValues[6];
extern const char* const kDsConsoleValues[2];

// Un juego completo de controles con nombre ("Xbox", "Teclado de Ana"...).
struct ControlProfile {
    QString name;
    std::array<int, CtlCount> keys{};
    PadMap pad{};
    int dead_left = 0, dead_right = 0;
};

struct AppConfig {
    std::array<int, CtlCount> keys{};                 // Qt::Key (0 = sin asignar)
    PadMap pad{};                                     // código del mando (PadCode::kNone = sin asignar)
    int dead_left = 0, dead_right = 0;                // zona muerta de los sticks, en %
    bool ds_stick_dpad = true;                        // en DS, el stick izquierdo también es la cruceta
    // Perfiles de controles. El que se usa (`profile`) está siempre copiado en los campos de arriba.
    std::vector<ControlProfile> profiles;
    int profile = 0;
    void store_profile();        // campos de arriba -> perfil actual
    void use_profile(int index); // perfil -> campos de arriba

    std::array<std::array<int, 2>, HkCount> hotkeys{}; // hasta dos códigos del mando
    int volume = 100;
    bool muted = false;
    QString games_dir;                                // carpeta de la biblioteca
    QString saves_dir, states_dir, system_dir;        // vacías = las de junto al programa
    int ds_bios = 0;                                  // índice en kDsBiosValues
    bool ds_dsi = false;                              // modo DSi (con los archivos del usuario)
    int ds_language = 0;                              // índice en kDsLanguageValues

    static AppConfig defaults();
    void load(QSettings& s);
    void save(QSettings& s) const;
    static std::array<int, CtlCount> default_keys();
    static std::array<std::array<int, 2>, HkCount> default_hotkeys();
};

QString pad_code_name(int code);
QString hotkey_name(const std::array<int, 2>& codes);
QString key_name(int qt_key);
