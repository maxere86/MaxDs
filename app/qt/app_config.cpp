#include "tr.h"
#include "app_config.h"

#include <QKeySequence>
#include <QStringList>

const ControlInfo kControlInfo[CtlCount] = {
    {"arriba", N("Cruceta ↑")},   {"abajo", N("Cruceta ↓")}, {"izquierda", N("Cruceta ←")}, {"derecha", N("Cruceta →")},
    {"a", "A"},                {"b", "B"},             {"x", "X"},                 {"y", "Y"},
    {"l", "L"},                {"r", "R"},             {"zl", N("ZL (solo 3DS)")},    {"zr", N("ZR (solo 3DS)")},
    {"start", "Start"},        {"select", "Select"},
    {"stick_arriba", N("Stick ↑ (3DS)")}, {"stick_abajo", N("Stick ↓ (3DS)")},
    {"stick_izquierda", N("Stick ← (3DS)")}, {"stick_derecha", N("Stick → (3DS)")},
};

const ControlInfo kHotkeyInfo[HkCount] = {
    {"guardar_estado", N("Guardar estado")},
    {"cargar_estado", N("Cargar estado")},
    {"avance_rapido", N("Avance rápido (mantener)")},
    {"rebobinar", N("Rebobinar (mantener)")},
    {"pausa", N("Pausa")},
    {"ranura_siguiente", N("Ranura siguiente")},
    {"biblioteca", N("Menú del juego (pausa, estados, biblioteca)")},
};

const char* const kDsBiosValues[2] = {"propias si están", "siempre las libres"};
const char* const kDsBiosNames[2] = {N("Usar las mías si están en la carpeta (si no, las libres)"),
                                     N("Usar siempre las libres de melonDS")};
const char* const kDsConsoleValues[2] = {"DS", "DSi (necesita tus archivos de DSi)"};
const char* const kDsLanguageValues[6] = {N("español"), N("inglés"), N("francés"), N("alemán"), "italiano", N("japonés")};

std::array<int, CtlCount> AppConfig::default_keys() {
    return {Qt::Key_Up, Qt::Key_Down, Qt::Key_Left, Qt::Key_Right,
            Qt::Key_X,  Qt::Key_Z,    Qt::Key_S,    Qt::Key_A,
            Qt::Key_Q,  Qt::Key_W,    Qt::Key_1,    Qt::Key_2,
            Qt::Key_Return, Qt::Key_Backspace,
            Qt::Key_I,  Qt::Key_K,    Qt::Key_J,    Qt::Key_L};
}

std::array<std::array<int, 2>, HkCount> AppConfig::default_hotkeys() {
    using namespace PadCode;
    const int back = button(SDL_CONTROLLER_BUTTON_BACK);
    return {{
        {back, button(SDL_CONTROLLER_BUTTON_RIGHTSHOULDER)},  // guardar: View + RB
        {back, button(SDL_CONTROLLER_BUTTON_LEFTSHOULDER)},   // cargar: View + LB
        {back, axis(SDL_CONTROLLER_AXIS_TRIGGERRIGHT, false)}, // avance rápido: View + RT (R3 toca la pantalla)
        {back, axis(SDL_CONTROLLER_AXIS_TRIGGERLEFT, false)}, // rebobinar: View + LT
        {back, button(SDL_CONTROLLER_BUTTON_START)},          // pausa: View + Menu
        {back, button(SDL_CONTROLLER_BUTTON_DPAD_RIGHT)},     // ranura siguiente: View + →
        {button(SDL_CONTROLLER_BUTTON_GUIDE), kNone},         // menú del juego: botón Xbox
    }};
}

AppConfig AppConfig::defaults() {
    AppConfig c;
    c.keys = default_keys();
    c.pad = default_pad_map();
    c.hotkeys = default_hotkeys();
    return c;
}

void AppConfig::load(QSettings& s) {
    *this = defaults();
    s.beginGroup("teclado");
    for (int i = 0; i < CtlCount; ++i) keys[i] = s.value(kControlInfo[i].key, keys[i]).toInt();
    s.endGroup();
    s.beginGroup("mando");
    for (int i = 0; i < CtlCount; ++i) pad[i] = s.value(kControlInfo[i].key, pad[i]).toInt();
    s.endGroup();
    s.beginGroup("atajos_mando");
    for (int i = 0; i < HkCount; ++i) {
        if (!s.contains(kHotkeyInfo[i].key)) continue;
        QStringList parts = s.value(kHotkeyInfo[i].key).toString().split(',', Qt::SkipEmptyParts);
        hotkeys[i] = {PadCode::kNone, PadCode::kNone};
        for (int j = 0; j < 2 && j < parts.size(); ++j) hotkeys[i][j] = parts[j].trimmed().toInt();
    }
    // Antes el avance rápido era el clic del stick derecho, que ahora toca la pantalla táctil.
    if (hotkeys[HkFast][0] == PadCode::button(SDL_CONTROLLER_BUTTON_RIGHTSTICK) && hotkeys[HkFast][1] == PadCode::kNone)
        hotkeys[HkFast] = default_hotkeys()[HkFast];
    s.endGroup();
    volume = s.value("audio/volumen", 100).toInt();
    muted = s.value("audio/silencio", false).toBool();
    games_dir = s.value("carpeta_juegos").toString();
    saves_dir = s.value("carpetas/partidas").toString();
    states_dir = s.value("carpetas/estados").toString();
    system_dir = s.value("carpetas/sistema").toString();
    QString bios = s.value("opciones_melonDS/melonds_bios").toString();
    QString lang = s.value("opciones_melonDS/melonds_idioma").toString();
    for (int i = 0; i < 2; ++i) if (bios == QString::fromUtf8(kDsBiosValues[i])) ds_bios = i;
    for (int i = 0; i < 6; ++i) if (lang == QString::fromUtf8(kDsLanguageValues[i])) ds_language = i;
    ds_dsi = s.value("opciones_melonDS/melonds_consola").toString() == QString::fromUtf8(kDsConsoleValues[1]);
}

void AppConfig::save(QSettings& s) const {
    s.beginGroup("teclado");
    for (int i = 0; i < CtlCount; ++i) s.setValue(kControlInfo[i].key, keys[i]);
    s.endGroup();
    s.beginGroup("mando");
    for (int i = 0; i < CtlCount; ++i) s.setValue(kControlInfo[i].key, pad[i]);
    s.endGroup();
    s.beginGroup("atajos_mando");
    for (int i = 0; i < HkCount; ++i) {
        QStringList parts;
        for (int code : hotkeys[i]) if (code != PadCode::kNone) parts << QString::number(code);
        s.setValue(kHotkeyInfo[i].key, parts.join(','));
    }
    s.endGroup();
    s.setValue("audio/volumen", volume);
    s.setValue("audio/silencio", muted);
    s.setValue("carpeta_juegos", games_dir);
    s.setValue("carpetas/partidas", saves_dir);
    s.setValue("carpetas/estados", states_dir);
    s.setValue("carpetas/sistema", system_dir);
    s.setValue("opciones_melonDS/melonds_bios", QString::fromUtf8(kDsBiosValues[ds_bios]));
    s.setValue("opciones_melonDS/melonds_idioma", QString::fromUtf8(kDsLanguageValues[ds_language]));
    s.setValue("opciones_melonDS/melonds_consola", QString::fromUtf8(kDsConsoleValues[ds_dsi ? 1 : 0]));
}

QString pad_code_name(int code) {
    if (code == PadCode::kNone) return "—";
    if (!PadCode::is_axis(code)) {
        switch (code) {
        case SDL_CONTROLLER_BUTTON_A:             return "A";
        case SDL_CONTROLLER_BUTTON_B:             return "B";
        case SDL_CONTROLLER_BUTTON_X:             return "X";
        case SDL_CONTROLLER_BUTTON_Y:             return "Y";
        case SDL_CONTROLLER_BUTTON_BACK:          return T("View");
        case SDL_CONTROLLER_BUTTON_GUIDE:         return T("Botón Xbox");
        case SDL_CONTROLLER_BUTTON_START:         return T("Menu");
        case SDL_CONTROLLER_BUTTON_LEFTSTICK:     return T("Clic stick izq.");
        case SDL_CONTROLLER_BUTTON_RIGHTSTICK:    return T("Clic stick der.");
        case SDL_CONTROLLER_BUTTON_LEFTSHOULDER:  return "LB";
        case SDL_CONTROLLER_BUTTON_RIGHTSHOULDER: return "RB";
        case SDL_CONTROLLER_BUTTON_DPAD_UP:       return T("Cruceta ↑");
        case SDL_CONTROLLER_BUTTON_DPAD_DOWN:     return T("Cruceta ↓");
        case SDL_CONTROLLER_BUTTON_DPAD_LEFT:     return T("Cruceta ←");
        case SDL_CONTROLLER_BUTTON_DPAD_RIGHT:    return T("Cruceta →");
        case SDL_CONTROLLER_BUTTON_MISC1:         return T("Compartir");
        case SDL_CONTROLLER_BUTTON_TOUCHPAD:      return T("Panel táctil");
        default:
            if (code >= SDL_CONTROLLER_BUTTON_PADDLE1 && code <= SDL_CONTROLLER_BUTTON_PADDLE4)
                return QString(T("Paleta %1")).arg(code - SDL_CONTROLLER_BUTTON_PADDLE1 + 1);
            return QString(T("Botón %1")).arg(code);
        }
    }
    int axis = (code - PadCode::kAxisBase) / 2;
    bool neg = (code - PadCode::kAxisBase) % 2 == 1;
    switch (axis) {
    case SDL_CONTROLLER_AXIS_LEFTX:        return neg ? T("Stick izq. ←") : T("Stick izq. →");
    case SDL_CONTROLLER_AXIS_LEFTY:        return neg ? T("Stick izq. ↑") : T("Stick izq. ↓");
    case SDL_CONTROLLER_AXIS_RIGHTX:       return neg ? T("Stick der. ←") : T("Stick der. →");
    case SDL_CONTROLLER_AXIS_RIGHTY:       return neg ? T("Stick der. ↑") : T("Stick der. ↓");
    case SDL_CONTROLLER_AXIS_TRIGGERLEFT:  return "LT";
    case SDL_CONTROLLER_AXIS_TRIGGERRIGHT: return "RT";
    default:                               return QString(T("Eje %1%2")).arg(axis).arg(neg ? "-" : "+");
    }
}

QString hotkey_name(const std::array<int, 2>& codes) {
    QStringList parts;
    for (int c : codes) if (c != PadCode::kNone) parts << pad_code_name(c);
    return parts.isEmpty() ? QString("—") : parts.join(" + ");
}

QString key_name(int qt_key) {
    if (qt_key == 0) return "—";
    return QKeySequence(qt_key).toString(QKeySequence::NativeText);
}
