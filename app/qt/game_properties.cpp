#include "game_properties.h"

#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSlider>
#include <QTabWidget>
#include <QVBoxLayout>
#include <algorithm>
#include <cstring>

#include "tr.h"

const char* const GameProperties::kFilterKey = "maxds_filtro";

namespace {

const char* const kSpeedKey = "citra_cpu_clock_percentage";

// Dónde va cada opción (citra_ = 3DS, melonds_ = DS). Las pestañas vacías no se muestran y las que el núcleo tenga y no estén aquí salen en Depuración -> Otras.
struct Place { const char *page, *group, *key, *name; };
const Place kPlaces[] = {
    {"General", N("Emulación"), "citra_region_value", N("Región")},
    {"General", N("Emulación"), "citra_cpu_clock_percentage", N("Velocidad de la CPU")},
    {"General", N("Disposición de las pantallas"), "citra_layout_option", N("Disposición")},
    {"General", N("Disposición de las pantallas"), "citra_swap_screen", N("Pantalla principal")},
    {"General", N("Disposición de las pantallas"), "citra_large_screen_proportion", N("Tamaño de la pantalla grande")},
    {"General", N("Disposición de las pantallas"), "citra_swap_screen_mode", N("Botón de intercambiar pantallas")},
    {"General", N("Disposición de las pantallas"), "melonds_layout", N("Disposición")},
    {"General", N("Disposición de las pantallas"), "melonds_swap", N("Intercambiar pantallas")},

    {"Sistema", N("Consola"), "citra_is_new_3ds", N("Modelo")},
    {"Sistema", N("Consola"), "citra_language_value", N("Idioma")},
    {"Sistema", N("Consola"), "melonds_consola", N("Modelo")},
    {"Sistema", N("Consola"), "melonds_bios", N("BIOS y firmware")},
    {"Sistema", N("Consola"), "melonds_idioma", N("Idioma (sin firmware propio)")},
    {"Sistema", N("Almacenamiento"), "citra_use_virtual_sd", N("Tarjeta SD virtual")},
    {"Sistema", N("Almacenamiento"), "citra_use_libretro_save_path", N("Carpeta de las partidas")},

    {"Mejoras", N("Imagen"), "citra_resolution_factor", N("Resolución interna")},
    {"Mejoras", N("Imagen"), "melonds_resolucion", N("Resolución interna")},
    {"Mejoras", N("Imagen"), "maxds_filtro", N("Filtro de pantalla")},
    {"Mejoras", N("Imagen"), "citra_texture_filter", N("Filtro de texturas")},
    {"Mejoras", N("Imagen"), "citra_texture_sampling", N("Muestreo de texturas")},
    {"Mejoras", N("3D estereoscópico"), "citra_render_3d", N("Modo 3D")},
    {"Mejoras", N("3D estereoscópico"), "citra_factor_3d", N("Profundidad")},
    {"Mejoras", N("Texturas HD"), "citra_custom_textures", N("Usar texturas personalizadas")},
    {"Mejoras", N("Texturas HD"), "citra_dump_textures", N("Extraer las texturas del juego")},

    {"Gráficos", N("Motor gráfico"), "citra_graphics_api", N("API gráfica")},
    {"Gráficos", N("Sombreadores"), "citra_use_hw_shader", N("Sombreadores por hardware")},
    {"Gráficos", N("Sombreadores"), "citra_shaders_accurate_mul", N("Multiplicación precisa")},
    {"Gráficos", N("Sombreadores"), "citra_shaders_fast_precision", N("Precisión rápida")},
    {"Gráficos", N("Sombreadores"), "citra_use_shader_jit", N("JIT de sombreadores")},
    {"Gráficos", N("Sombreadores"), "citra_use_disk_shader_cache", N("Guardar sombreadores en el disco")},

    {"Audio", N("Salida"), "citra_audio_emulation", N("Emulación de audio")},
    {"Audio", N("Micrófono"), "citra_input_type", N("Entrada")},

    {"Controles", N("Stick derecho"), "citra_analog_function", N("Función")},
    {"Controles", N("Stick derecho"), "citra_analog_deadzone", N("Zona muerta")},
    {"Controles", N("Pantalla táctil"), "citra_enable_mouse_touchscreen", N("Usar el ratón")},
    {"Controles", N("Pantalla táctil"), "citra_enable_touch_touchscreen", N("Usar una pantalla táctil")},
    {"Controles", N("Pantalla táctil"), "citra_enable_touch_pointer_timeout", N("Ocultar el cursor si no se usa")},
    {"Controles", N("Movimiento"), "citra_enable_motion", N("Giroscopio y acelerómetro")},
    {"Controles", N("Movimiento"), "citra_motion_sensitivity", N("Sensibilidad")},

    {"Depuración", N("CPU"), "citra_use_cpu_jit", N("JIT de la CPU (mucho más rápido)")},
    {"Depuración", N("CPU"), "citra_use_fastinterp", N("Intérprete rápido (si no se usa el JIT)")},
};
const char* const kPages[] = {N("General"), N("Sistema"), N("Mejoras"), N("Gráficos"), N("Audio"), N("Controles"), N("Depuración")};

// Nombres de los valores ("" = vale para cualquier opción).
struct ValueName { const char *key, *value, *name; };
const ValueName kValues[] = {
    {"", "enabled", N("Activado")}, {"", "disabled", N("Desactivado")},
    {"", "Auto", N("Automático")}, {"", "auto", N("Automático")}, {"", "none", N("Ninguno")},
    {"citra_region_value", "Japan", N("Japón")}, {"citra_region_value", "USA", N("Estados Unidos")},
    {"citra_region_value", "Europe", N("Europa")}, {"citra_region_value", "Korea", N("Corea")},
    {"citra_region_value", "Taiwan", N("Taiwán")},
    {"citra_language_value", "English", N("Inglés")}, {"citra_language_value", "Japanese", N("Japonés")},
    {"citra_language_value", "French", N("Francés")}, {"citra_language_value", "Spanish", N("Español")},
    {"citra_language_value", "German", N("Alemán")}, {"citra_language_value", "Italian", N("Italiano")},
    {"citra_language_value", "Dutch", N("Neerlandés")}, {"citra_language_value", "Portuguese", N("Portugués")},
    {"citra_language_value", "Russian", N("Ruso")}, {"citra_language_value", "Korean", N("Coreano")},
    {"citra_language_value", "Traditional Chinese", N("Chino tradicional")},
    {"citra_language_value", "Simplified Chinese", N("Chino simplificado")},
    {"citra_is_new_3ds", "Old 3DS", N("3DS original")},
    {"citra_use_libretro_save_path", "LibRetro Default", N("La de larpDs+ (recomendado)")},
    {"citra_use_libretro_save_path", "Azahar Default", N("La de Azahar")},
    {"citra_layout_option", "default", N("Una encima de otra")}, {"citra_layout_option", "single_screen", N("Solo una pantalla")},
    {"citra_layout_option", "large_screen", N("Una grande y una pequeña")}, {"citra_layout_option", "side_by_side", N("Lado a lado")},
    {"citra_swap_screen", "Top", N("La de arriba")}, {"citra_swap_screen", "Bottom", N("La de abajo")},
    {"citra_swap_screen_mode", "Toggle", N("Pulsar para cambiar")}, {"citra_swap_screen_mode", "Hold", N("Mantener pulsado")},
    {"citra_texture_sampling", "GameControlled", N("Como diga el juego")},
    {"citra_texture_sampling", "NearestNeighbor", N("Vecino más cercano")}, {"citra_texture_sampling", "Linear", N("Lineal")},
    {"citra_render_3d", "off", N("Apagado (2D)")}, {"citra_render_3d", "anaglyph", N("Anaglifo (gafas rojo/cian)")},
    {"citra_render_3d", "side-by-side", N("Lado a lado")}, {"citra_render_3d", "side-by-side-full", N("Lado a lado (ancho completo)")},
    {"citra_render_3d", "interlaced", N("Entrelazado (pantallas 3D)")}, {"citra_render_3d", "reverse-interlaced", N("Entrelazado invertido")},
    {"citra_render_3d", "cardboard", N("Cardboard VR")},
    {"citra_graphics_api", "Software", N("Software (muy lento)")},
    {"citra_audio_emulation", "hle", N("HLE (rápida)")}, {"citra_audio_emulation", "lle", N("LLE (precisa)")},
    {"citra_audio_emulation", "lle_multithread", N("LLE (precisa, varios hilos)")},
    {"citra_input_type", "static_noise", N("Ruido de prueba")}, {"citra_input_type", "frontend", N("Micrófono de larpDs+")},
    {"citra_analog_function", "c_stick_and_touchscreen", N("C-Stick y cursor táctil")},
    {"citra_analog_function", "touchscreen_pointer", N("Cursor táctil")}, {"citra_analog_function", "c_stick", N("C-Stick")},
    {"melonds_layout", "vertical", N("Una encima de otra")}, {"melonds_layout", "horizontal", N("Lado a lado")},
    {"melonds_layout", "grande", N("Una grande y una pequeña")}, {"melonds_layout", "una", N("Solo una pantalla")},
    {"melonds_swap", "no", N("No")}, {"melonds_swap", "si", N("Sí")},
    {"melonds_bios", "propias si están", N("Las tuyas, si están")}, {"melonds_bios", "siempre las libres", N("Siempre las libres")},
    {"melonds_consola", "DSi (necesita tus archivos de DSi)", N("DSi (necesita tus archivos de DSi)")},
    {"melonds_idioma", "español", N("Español")}, {"melonds_idioma", "inglés", N("Inglés")},
    {"melonds_idioma", "francés", N("Francés")}, {"melonds_idioma", "alemán", N("Alemán")},
    {"melonds_idioma", "italiano", N("Italiano")}, {"melonds_idioma", "japonés", N("Japonés")},
    {"maxds_filtro", "0", N("Píxeles nítidos (recomendado)")}, {"maxds_filtro", "1", N("Suave")},
    {"maxds_filtro", "2", N("Píxeles exactos (sin suavizar)")}, {"maxds_filtro", "3", N("Líneas de TV (scanlines)")},
    {"maxds_filtro", "4", N("Rejilla LCD (como la pantalla real)")},
};

QString value_name(const std::string& key, const std::string& value) {
    for (const ValueName& v : kValues)
        if (value == v.value && (!*v.key || key == v.key)) return T(v.name);
    QString text = QString::fromStdString(value);
    const bool ds = key == "melonds_resolucion";
    if (ds || key == "citra_resolution_factor") {
        int f = text.toInt();
        QString size = QString("%1x%2").arg((ds ? 256 : 400) * f).arg((ds ? 192 : 240) * f);
        return f == 1 ? QString(T("Nativa (%1)")).arg(size) : QString("%1x (%2)").arg(f).arg(size);
    }
    if (key == kSpeedKey || key == "citra_factor_3d" || key == "citra_analog_deadzone") return text + " %";
    if (key == "citra_motion_sensitivity") return QString::number(qRound(text.toDouble() * 100)) + " %";
    if (key == "citra_large_screen_proportion") return text + "x";
    return text;
}

// El núcleo pone primero el valor por defecto; los números se ven mejor en orden.
std::vector<std::string> ordered_values(const CoreOption& info) {
    std::vector<std::string> values = info.values;
    auto number = [](const std::string& s, double& out) { bool ok; out = QString::fromStdString(s).toDouble(&ok); return ok; };
    double d;
    if (std::all_of(values.begin(), values.end(), [&](const std::string& s) { return number(s, d); }))
        std::stable_sort(values.begin(), values.end(), [&](const std::string& a, const std::string& b) {
            double x, y;
            number(a, x); number(b, y);
            return x < y;
        });
    return values;
}

// Se resalta el nombre de lo que este juego cambia.
void mark_own(QLabel* label, bool own) {
    label->setStyleSheet(own ? "color: #a893ff; font-weight: 600;" : "");
}

} // namespace

GameProperties::GameProperties(const Info& info, const EmuSession::OptionList& global,
                               const std::map<std::string, std::string>& own, const QList<CheatEntry>& cheats, QWidget* parent)
    : QDialog(parent), global_(global), own_(own) {
    setWindowTitle(QString(T("Propiedades de %1")).arg(info.name));
    tabs_ = new QTabWidget;
    for (const char* page : kPages)
        if (QWidget* widget = build_page(page)) tabs_->addTab(widget, T(page));
    cheats_ = new CheatsEditor(cheats, info.console, false);
    tabs_->addTab(cheats_, T("Trucos"));

    auto* top = new QHBoxLayout;
    top->addWidget(build_info(info));
    top->addWidget(tabs_, 1);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    buttons->button(QDialogButtonBox::Ok)->setText(T("Aceptar"));
    buttons->button(QDialogButtonBox::Cancel)->setText(T("Cancelar"));
    connect(buttons, &QDialogButtonBox::accepted, this, &GameProperties::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    auto* outer = new QVBoxLayout(this);
    outer->addLayout(top, 1);
    outer->addWidget(buttons);
    resize(940, 660);
}

QWidget* GameProperties::build_info(const Info& info) {
    auto* box = new QGroupBox(T("Información"));
    box->setFixedWidth(250);
    auto* layout = new QVBoxLayout(box);
    auto* icon = new QLabel;
    icon->setAlignment(Qt::AlignCenter);
    if (!info.icon.isNull()) // el de DS es de 32x32: a 4x justos queda nítido
        icon->setPixmap(QPixmap::fromImage(info.icon.scaled(128, 128, Qt::KeepAspectRatio,
            info.console == "DS" ? Qt::FastTransformation : Qt::SmoothTransformation)));
    layout->addWidget(icon);
    layout->addSpacing(6);
    auto* form = new QFormLayout;
    auto row = [&](const QString& name, const QString& value) {
        auto* edit = new QLineEdit(value);
        edit->setReadOnly(true);
        edit->setCursorPosition(0);
        edit->setToolTip(value);
        form->addRow(name, edit);
    };
    row(T("Nombre"), info.name);
    row(info.console == "DS" ? T("Código") : T("ID de título"), info.id);
    row(T("Versión"), info.version);
    if (info.console != "DS") {
        row(T("Actualización"), info.update);
        row("DLC", info.dlc);
    }
    row(T("Formato"), info.format);
    row(T("Tamaño"), info.size);
    row(T("Archivo"), info.path);
    layout->addLayout(form);
    layout->addStretch(1);
    auto* note = new QLabel(T("Lo que está en morado es propio de este juego; lo demás usa la configuración global."));
    note->setWordWrap(true);
    note->setStyleSheet("color: palette(placeholder-text);");
    layout->addWidget(note);
    auto* reset = new QPushButton(T("Restablecer ajustes del juego"));
    reset->setAutoDefault(false);
    reset->setToolTip(T("Todo vuelve a usar la configuración global. Los trucos no se borran."));
    connect(reset, &QPushButton::clicked, this, [this] { for (auto& [key, field] : fields_) field.reset(); });
    layout->addWidget(reset);
    return box;
}

// nullptr si el núcleo no tiene ninguna opción de esa pestaña.
QWidget* GameProperties::build_page(const char* page) {
    auto* widget = new QWidget;
    auto* layout = new QVBoxLayout(widget);
    std::map<std::string, QFormLayout*> groups;
    auto group = [&](const char* name) {
        QFormLayout*& form = groups[name];
        if (!form) {
            auto* box = new QGroupBox(T(name));
            form = new QFormLayout(box);
            form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
            layout->addWidget(box);
        }
        return form;
    };
    for (const Place& p : kPlaces) {
        if (std::strcmp(p.page, page) != 0 || !global_.info.count(p.key)) continue;
        if (std::strcmp(p.key, kSpeedKey) == 0) add_speed(group(p.group), p.key, T(p.name));
        else add_option(group(p.group), p.key, T(p.name));
    }
    if (std::strcmp(page, "Depuración") == 0)
        for (const std::string& key : global_.order) {
            bool known = std::any_of(std::begin(kPlaces), std::end(kPlaces), [&](const Place& p) { return key == p.key; });
            const CoreOption& info = global_.info.at(key);
            if (!known && info.values.size() > 1) add_option(group(N("Otras")), key, QString::fromStdString(info.description));
        }
    if (groups.empty()) { delete widget; return nullptr; }
    layout->addStretch(1);
    return widget;
}

void GameProperties::add_option(QFormLayout* form, const std::string& key, const QString& name) {
    auto* label = new QLabel(name);
    auto* box = new QComboBox;
    box->addItem(QString(T("Usar la global (%1)")).arg(value_name(key, global_.values.at(key))), QString());
    box->insertSeparator(1);
    for (const std::string& v : ordered_values(global_.info.at(key))) box->addItem(value_name(key, v), QString::fromStdString(v));
    auto own = own_.find(key);
    if (own != own_.end()) box->setCurrentIndex(std::max(0, box->findData(QString::fromStdString(own->second))));
    label->setMinimumWidth(210);
    mark_own(label, box->currentIndex() > 0);
    connect(box, &QComboBox::currentIndexChanged, this, [label](int i) { mark_own(label, i > 0); });
    form->addRow(label, box);
    fields_[key] = {[box] { return box->currentData().toString().toStdString(); }, [box] { box->setCurrentIndex(0); }};
}

// Como en Citra: usar la velocidad global o fijar una con la barra.
void GameProperties::add_speed(QFormLayout* form, const std::string& key, const QString& name) {
    const std::vector<std::string> values = ordered_values(global_.info.at(key));
    auto index_of = [values](const std::string& v) {
        auto it = std::find(values.begin(), values.end(), v);
        return it == values.end() ? -1 : int(it - values.begin());
    };
    const int general = std::max(0, index_of(global_.values.at(key)));
    auto own = own_.find(key);
    const int mine = own == own_.end() ? -1 : index_of(own->second);

    auto* label = new QLabel(name);
    label->setMinimumWidth(210);
    auto* row = new QWidget;
    auto* line = new QHBoxLayout(row);
    line->setContentsMargins(0, 0, 0, 0);
    auto* box = new QComboBox;
    box->addItems({T("Usar la global"), T("Fijar velocidad")});
    auto* slider = new QSlider(Qt::Horizontal);
    slider->setRange(0, int(values.size()) - 1);
    slider->setPageStep(1);
    slider->setTickPosition(QSlider::TicksBelow);
    auto* percent = new QLabel;
    percent->setMinimumWidth(48);
    percent->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    line->addWidget(box);
    line->addWidget(slider, 1);
    line->addWidget(percent);
    connect(slider, &QSlider::valueChanged, this, [percent, values, key](int i) { percent->setText(value_name(key, values[size_t(i)])); });
    auto apply = [label, slider, general](int mode) {
        slider->setEnabled(mode == 1);
        if (mode == 0) slider->setValue(general);
        mark_own(label, mode == 1);
    };
    connect(box, &QComboBox::currentIndexChanged, this, apply);
    slider->setValue(mine >= 0 ? mine : general);
    percent->setText(value_name(key, values[size_t(slider->value())]));
    box->setCurrentIndex(mine >= 0 ? 1 : 0);
    apply(box->currentIndex());
    form->addRow(label, row);
    fields_[key] = {[box, slider, values] { return box->currentIndex() == 1 ? values[size_t(slider->value())] : std::string(); },
                    [box] { box->setCurrentIndex(0); }};
}

std::map<std::string, std::string> GameProperties::own_options() const {
    std::map<std::string, std::string> out;
    for (const auto& [key, field] : fields_) {
        std::string v = field.value();
        if (!v.empty()) out[key] = v;
    }
    return out;
}

void GameProperties::accept() {
    if (!cheats_->validate()) { // hay un truco mal escrito: se enseña
        tabs_->setCurrentWidget(cheats_);
        return;
    }
    QDialog::accept();
}
