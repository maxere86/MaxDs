#include "tr.h"
#include "config_dialog.h"

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDesktopServices>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QSignalBlocker>
#include <QScrollArea>
#include <QSlider>
#include <QTabWidget>
#include <QUrl>
#include <QVBoxLayout>
#include <algorithm>

#include "input.h"

namespace {

// Teclas que ya usan los menús o el bucle: no se pueden asignar a botones de la consola.
bool reserved_key(int key) {
    switch (key) {
    case Qt::Key_Tab: case Qt::Key_Escape:
    case Qt::Key_F1: case Qt::Key_F5: case Qt::Key_F6: case Qt::Key_F7: case Qt::Key_F8: case Qt::Key_F9: case Qt::Key_F10: case Qt::Key_F11: case Qt::Key_F12:
    case Qt::Key_R: // mantener R = rebobinar
    case Qt::Key_M: // mantener M = soplar al micrófono
    case Qt::Key_Control: case Qt::Key_Alt: case Qt::Key_Meta:
        return true;
    default:
        return false;
    }
}

QLabel* note(const QString& text, QWidget* parent) {
    auto* l = new QLabel(text, parent);
    l->setWordWrap(true);
    l->setStyleSheet("color: palette(placeholder-text);");
    return l;
}

constexpr int kCaptureTimeoutMs = 6000;

// Orden en que "Asignar todo" pide los botones.
const int kAutoOrder[CtlCount] = {
    CtlA, CtlB, CtlX, CtlY, CtlUp, CtlDown, CtlLeft, CtlRight, CtlL, CtlR, CtlZL, CtlZR,
    CtlStickUp, CtlStickDown, CtlStickLeft, CtlStickRight, CtlCUp, CtlCDown, CtlCLeft, CtlCRight,
    CtlStart, CtlSelect, CtlTouch,
};

const char* const kPressedStyle = "background: #7c5cff; color: white;";

} // namespace

// ==================================================================== KeyCaptureButton

void KeyCaptureButton::start_capture() {
    capturing_ = true;
    setText(T("Pulsa una tecla…"));
    setFocus();
    grabKeyboard();
}

void KeyCaptureButton::stop_capture() {
    if (!capturing_) return;
    capturing_ = false;
    releaseKeyboard();
}

bool KeyCaptureButton::event(QEvent* e) {
    // Se captura en event() para recibir también Tab y las flechas, que Qt usa para moverse.
    if (capturing_ && e->type() == QEvent::KeyPress) {
        auto* k = static_cast<QKeyEvent*>(e);
        if (k->isAutoRepeat()) return true;
        int key = k->key() == Qt::Key_Enter ? int(Qt::Key_Return) : k->key(); // como al jugar
        stop_capture();
        if (key == Qt::Key_Escape) emit capture_cancelled();
        else if (key == Qt::Key_Delete) emit key_captured(0);
        else emit key_captured(key);
        return true;
    }
    if (capturing_ && (e->type() == QEvent::KeyRelease || e->type() == QEvent::ShortcutOverride)) {
        e->accept();
        return true;
    }
    return QPushButton::event(e);
}

void KeyCaptureButton::focusOutEvent(QFocusEvent* e) {
    if (capturing_) {
        stop_capture();
        emit capture_cancelled();
    }
    QPushButton::focusOutEvent(e);
}

// ==================================================================== ConfigDialog

ConfigDialog::ConfigDialog(const AppConfig& config, Input& input, const QString& base_dir, QWidget* parent)
    : QDialog(parent), cfg_(config), input_(input), base_dir_(base_dir) {
    setWindowTitle(T("Configuración"));
    auto* layout = new QVBoxLayout(this);
    tabs_ = new QTabWidget(this);
    tabs_->addTab(build_controls_page(), T("Controles"));
    tabs_->addTab(build_hotkeys_page(), T("Atajos del mando"));
    tabs_->addTab(build_audio_page(), T("Audio"));
    tabs_->addTab(build_folders_page(), T("Carpetas"));
    tabs_->addTab(build_ds_page(), T("DS"));
    layout->addWidget(tabs_, 1);

    status_ = new QLabel(this);
    status_->setWordWrap(true);
    layout->addWidget(status_);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    buttons->button(QDialogButtonBox::Ok)->setText(T("Guardar"));
    buttons->button(QDialogButtonBox::Cancel)->setText(T("Cancelar"));
    // Que Enter no cierre la ventana mientras se asigna una tecla.
    buttons->button(QDialogButtonBox::Ok)->setAutoDefault(false);
    buttons->button(QDialogButtonBox::Ok)->setDefault(false);
    connect(buttons, &QDialogButtonBox::accepted, this, [this] {
        cancel_captures();
        cfg_.store_profile();
        cfg_.volume = volume_->value();
        cfg_.muted = mute_->isChecked();
        cfg_.ds_bios = ds_bios_->currentIndex();
        cfg_.ds_language = ds_language_->currentIndex();
        cfg_.ds_dsi = ds_console_->currentIndex() == 1;
        accept();
    });
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    layout->addWidget(buttons);

    pad_timer_.setInterval(16);
    connect(&pad_timer_, &QTimer::timeout, this, &ConfigDialog::pad_tick);
    // Mostrar qué mando hay conectado (y detectar si se conecta uno con la ventana abierta).
    auto update_pad = [this] {
        if (pad_target_ == Target::None) input_.poll_pad();
        pad_label_->setText(input_.has_pad() ? QString(T("Mando conectado: <b>%1</b>")).arg(QString::fromUtf8(input_.pad_name()).toHtmlEscaped())
                                             : QString(T("No hay ningún mando conectado.")));
    };
    auto* hotplug = new QTimer(this);
    connect(hotplug, &QTimer::timeout, this, update_pad);
    hotplug->start(250);
    update_pad();
    auto* lights = new QTimer(this);
    connect(lights, &QTimer::timeout, this, &ConfigDialog::light_pressed);
    lights->start(30);
    qApp->installEventFilter(this);

    refresh_profiles();
    refresh_buttons();
    resize(880, 720);
}

void ConfigDialog::show_page(Page page) { tabs_->setCurrentIndex(int(page)); }

void ConfigDialog::set_status(const QString& text) { status_->setText(text); }

// ---- Controles, al estilo de Citra: perfiles arriba y los botones por grupos

QWidget* ConfigDialog::build_controls_page() {
    key_buttons_.assign(CtlCount, nullptr);
    pad_buttons_.assign(CtlCount, nullptr);
    auto* page = new QWidget(this);
    auto* outer = new QVBoxLayout(page);
    outer->addWidget(build_profile_bar());
    pad_label_ = new QLabel(page);
    outer->addWidget(pad_label_);

    struct Cell { int control; const char* name; };
    struct Group { const char* title; Cell cells[4]; };
    const Group groups[] = {
        {N("Botones"), {{CtlA, "A"}, {CtlB, "B"}, {CtlX, "X"}, {CtlY, "Y"}}},
        {N("Cruceta"), {{CtlUp, N("Arriba")}, {CtlDown, N("Abajo")}, {CtlLeft, N("Izquierda")}, {CtlRight, N("Derecha")}}},
        {N("Gatillos"), {{CtlL, "L"}, {CtlR, "R"}, {CtlZL, N("ZL (solo 3DS)")}, {CtlZR, N("ZR (solo 3DS)")}}},
        {N("Stick (3DS)"), {{CtlStickUp, N("Arriba")}, {CtlStickDown, N("Abajo")}, {CtlStickLeft, N("Izquierda")}, {CtlStickRight, N("Derecha")}}},
        {N("C-Stick y cursor táctil"), {{CtlCUp, N("Arriba")}, {CtlCDown, N("Abajo")}, {CtlCLeft, N("Izquierda")}, {CtlCRight, N("Derecha")}}},
        {N("Otros"), {{CtlStart, "Start"}, {CtlSelect, "Select"}, {CtlTouch, N("Tocar con el cursor")}, {-1, nullptr}}},
    };
    auto* grid = new QGridLayout;
    int n = 0;
    for (const Group& g : groups) {
        auto* box = new QGroupBox(T(g.title), page);
        auto* column = new QVBoxLayout(box);
        auto* cells = new QGridLayout;
        for (int i = 0; i < 4; ++i)
            if (g.cells[i].control >= 0) cells->addWidget(build_control_cell(g.cells[i].control, g.cells[i].name), i / 2, i % 2);
        cells->setColumnStretch(0, 1);
        cells->setColumnStretch(1, 1);
        column->addLayout(cells);
        if (g.cells[0].control == CtlStickUp) {
            dead_left_ = build_dead_zone(column, &AppConfig::dead_left);
            auto* dpad = new QCheckBox(T("En DS, usarlo como cruceta"), box);
            dpad->setFocusPolicy(Qt::TabFocus);
            dpad->setToolTip(T("La DS no tiene stick. Así mueves al personaje con el stick o con la cruceta, sin asignar nada."));
            dpad->setChecked(cfg_.ds_stick_dpad);
            connect(dpad, &QCheckBox::toggled, this, [this](bool on) { cfg_.ds_stick_dpad = on; });
            column->addWidget(dpad);
        }
        if (g.cells[0].control == CtlCUp) dead_right_ = build_dead_zone(column, &AppConfig::dead_right);
        column->addStretch(1);
        grid->addWidget(box, n / 3, n % 3);
        grid->setColumnStretch(n % 3, 1);
        ++n;
    }
    outer->addLayout(grid);
    outer->addStretch(1);

    auto* row = new QHBoxLayout();
    auto add = [&](const QString& text, auto action) {
        auto* b = new QPushButton(text, page);
        b->setAutoDefault(false);
        connect(b, &QPushButton::clicked, this, action);
        row->addWidget(b);
        return b;
    };
    add(T("Asignar todo el teclado"), [this] { start_auto(Auto::Keys); });
    add(T("Asignar todo el mando"), [this] { start_auto(Auto::Pad); });
    row->addStretch(1);
    add(T("Borrar todo"), [this] {
        cancel_captures();
        cfg_.keys.fill(0);
        cfg_.pad.fill(PadCode::kNone);
        refresh_buttons();
    });
    add(T("Predeterminado"), [this] {
        cancel_captures();
        cfg_.keys = AppConfig::default_keys();
        cfg_.pad = default_pad_map();
        cfg_.dead_left = cfg_.dead_right = 0;
        refresh_buttons();
    });
    outer->addLayout(row);
    outer->addWidget(note(T("Haz clic en una casilla y pulsa la tecla (arriba) o el botón del mando (abajo). Esc cancela. "
                          "Clic derecho: borrar o volver al valor de fábrica. Lo que pulses se ilumina. "
                          "El ratón siempre toca la pantalla táctil."), page));
    return page;
}

QWidget* ConfigDialog::build_control_cell(int control, const char* name) {
    auto* cell = new QWidget;
    auto* layout = new QVBoxLayout(cell);
    layout->setContentsMargins(0, 0, 0, 4);
    layout->setSpacing(2);
    auto* label = new QLabel(T(name), cell);
    label->setAlignment(Qt::AlignCenter);
    layout->addWidget(label);

    auto* kb = new KeyCaptureButton(cell);
    auto* pb = new QPushButton(cell);
    key_buttons_[size_t(control)] = kb;
    pad_buttons_[size_t(control)] = pb;
    for (QPushButton* b : {static_cast<QPushButton*>(kb), pb}) {
        b->setAutoDefault(false);
        b->setMinimumWidth(112);
        b->setContextMenuPolicy(Qt::CustomContextMenu);
        layout->addWidget(b);
        const bool keyboard = b == kb;
        connect(b, &QWidget::customContextMenuRequested, this, [this, b, control, keyboard](const QPoint& at) {
            cancel_captures();
            QMenu menu(this);
            QAction* clear = menu.addAction(T("Borrar"));
            QAction* reset = menu.addAction(T("Valor de fábrica"));
            QAction* chosen = menu.exec(b->mapToGlobal(at));
            if (!chosen) return;
            const size_t c = size_t(control);
            if (keyboard) {
                key_done(control, chosen == clear ? 0 : AppConfig::default_keys()[c]);
                return;
            }
            const int code = chosen == reset ? default_pad_map()[c] : PadCode::kNone;
            for (int& other : cfg_.pad) if (other == code) other = PadCode::kNone;
            cfg_.pad[c] = code;
            refresh_buttons();
        });
    }
    connect(kb, &QPushButton::clicked, this, [this, control] { cancel_captures(); start_key_capture(control); });
    connect(kb, &KeyCaptureButton::key_captured, this, [this, control](int key) { key_done(control, key); });
    connect(kb, &KeyCaptureButton::capture_cancelled, this, [this] {
        if (auto_ == Auto::Keys) { auto_ = Auto::None; set_status(QString()); }
        refresh_buttons();
    });
    connect(pb, &QPushButton::clicked, this, [this, control] { cancel_captures(); start_pad_capture(Target::Control, control); });
    return cell;
}

QSlider* ConfigDialog::build_dead_zone(QVBoxLayout* layout, int AppConfig::*field) {
    auto* row = new QHBoxLayout;
    auto* name = new QLabel(T("Zona muerta"));
    auto* slider = new QSlider(Qt::Horizontal);
    auto* value = new QLabel("0 %");
    slider->setRange(0, 50);
    slider->setFocusPolicy(Qt::TabFocus); // y las flechas moverían la barra
    slider->setToolTip(T("Súbela si el personaje se mueve solo. Se suma a la pequeña zona muerta que ya aplica cada consola."));
    value->setMinimumWidth(36);
    value->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    connect(slider, &QSlider::valueChanged, this, [this, value, field](int v) {
        cfg_.*field = v;
        value->setText(QString("%1 %").arg(v));
    });
    row->addWidget(name);
    row->addWidget(slider, 1);
    row->addWidget(value);
    layout->addLayout(row);
    return slider;
}

// ---- Perfiles

QWidget* ConfigDialog::build_profile_bar() {
    auto* bar = new QWidget;
    auto* row = new QHBoxLayout(bar);
    row->setContentsMargins(0, 0, 0, 0);
    row->addWidget(new QLabel(T("Perfil:")));
    profile_box_ = new QComboBox;
    profile_box_->setFocusPolicy(Qt::TabFocus); // con el foco, pulsar una letra cambiaría de perfil
    connect(profile_box_, &QComboBox::activated, this, &ConfigDialog::change_profile);
    row->addWidget(profile_box_, 1);
    auto add = [&](const QString& text, auto action) {
        auto* b = new QPushButton(text);
        b->setAutoDefault(false);
        connect(b, &QPushButton::clicked, this, action);
        row->addWidget(b);
        return b;
    };
    add(T("Nuevo…"), [this] { // empieza como una copia del actual
        QString name = ask_profile_name(T("Perfil nuevo"), QString());
        if (name.isEmpty()) return;
        cfg_.store_profile();
        ControlProfile copy = cfg_.profiles[size_t(cfg_.profile)];
        copy.name = name;
        cfg_.profiles.push_back(copy);
        cfg_.use_profile(int(cfg_.profiles.size()) - 1);
        refresh_profiles();
        refresh_buttons();
    });
    add(T("Renombrar…"), [this] {
        QString& current = cfg_.profiles[size_t(cfg_.profile)].name;
        QString name = ask_profile_name(T("Renombrar perfil"), current);
        if (!name.isEmpty()) current = name;
        refresh_profiles();
    });
    profile_remove_ = add(T("Borrar"), [this] {
        cancel_captures();
        if (cfg_.profiles.size() < 2) return;
        if (QMessageBox::question(this, T("Borrar perfil"),
                QString(T("¿Borrar el perfil «%1»?")).arg(cfg_.profiles[size_t(cfg_.profile)].name)) != QMessageBox::Yes) return;
        cfg_.profiles.erase(cfg_.profiles.begin() + cfg_.profile);
        cfg_.use_profile(std::min(cfg_.profile, int(cfg_.profiles.size()) - 1));
        refresh_profiles();
        refresh_buttons();
    });
    return bar;
}

QString ConfigDialog::ask_profile_name(const QString& title, const QString& text) {
    cancel_captures();
    bool ok = false;
    QString name = QInputDialog::getText(this, title, T("Nombre:"), QLineEdit::Normal, text, &ok).trimmed();
    if (!ok || name.isEmpty() || name == text) return QString();
    for (const ControlProfile& p : cfg_.profiles)
        if (p.name.compare(name, Qt::CaseInsensitive) == 0 && p.name != text) {
            QMessageBox::information(this, title, T("Ya hay un perfil con ese nombre."));
            return QString();
        }
    return name;
}

void ConfigDialog::refresh_profiles() {
    QSignalBlocker block(profile_box_);
    profile_box_->clear();
    for (const ControlProfile& p : cfg_.profiles) profile_box_->addItem(p.name);
    profile_box_->setCurrentIndex(cfg_.profile);
    profile_remove_->setEnabled(cfg_.profiles.size() > 1);
}

void ConfigDialog::change_profile(int index) {
    cancel_captures();
    cfg_.store_profile();
    cfg_.use_profile(index);
    set_status(QString());
    refresh_buttons();
}

// ---- Asignar

void ConfigDialog::cancel_captures() {
    auto_ = Auto::None;
    stop_pad_capture();
    for (auto* kb : key_buttons_) kb->stop_capture();
    set_status(QString());
    refresh_buttons();
}

void ConfigDialog::start_key_capture(int control) { key_buttons_[size_t(control)]->start_capture(); }

void ConfigDialog::key_done(int control, int key) {
    if (key != 0 && reserved_key(key)) {
        set_status(QString(T("La tecla %1 ya es un atajo del programa; elige otra.")).arg(key_name(key)));
        if (auto_ == Auto::Keys) start_key_capture(control); // se vuelve a pedir
        refresh_buttons();
        return;
    }
    if (auto_ == Auto::None) set_status(QString());
    if (key != 0)
        for (int j = 0; j < CtlCount; ++j)
            if (j != control && cfg_.keys[size_t(j)] == key) {
                cfg_.keys[size_t(j)] = 0;
                if (auto_ == Auto::None)
                    set_status(QString(T("%1 estaba en «%2»: ese botón queda sin tecla.")).arg(key_name(key), T(kControlInfo[j].name)));
            }
    cfg_.keys[size_t(control)] = key;
    refresh_buttons();
    if (auto_ == Auto::Keys) { ++auto_step_; next_auto(); }
}

void ConfigDialog::start_auto(Auto what) {
    cancel_captures();
    if (what == Auto::Pad && !input_.has_pad()) { set_status(T("Conecta un mando para asignar sus botones.")); return; }
    auto_ = what;
    auto_step_ = 0;
    next_auto();
}

void ConfigDialog::next_auto() {
    if (auto_step_ >= CtlCount) {
        auto_ = Auto::None;
        set_status(T("Listo: todos los botones asignados. Pulsa Guardar para usarlos."));
        return;
    }
    const int control = kAutoOrder[auto_step_];
    if (auto_ == Auto::Keys) start_key_capture(control);
    else start_pad_capture(Target::Control, control);
    set_status(QString(auto_ == Auto::Keys ? T("%1 de %2: pulsa la tecla para «%3». Supr la deja vacía; Esc termina.")
                                           : T("%1 de %2: pulsa el botón del mando para «%3». Esc termina."))
                   .arg(auto_step_ + 1).arg(int(CtlCount)).arg(T(kControlInfo[control].name)));
}

// Lo que se pulsa en el teclado o en el mando se ve al momento en su casilla.
void ConfigDialog::light_pressed() {
    if (tabs_->currentIndex() != PageControls) return;
    if (pad_target_ == Target::None) input_.poll_pad();
    for (int i = 0; i < CtlCount; ++i) {
        QPushButton* b = pad_buttons_[size_t(i)];
        const QString style = pad_target_ == Target::None && input_.active(cfg_.pad[size_t(i)]) ? kPressedStyle : "";
        if (b->styleSheet() != style) b->setStyleSheet(style);
        KeyCaptureButton* k = key_buttons_[size_t(i)];
        const QString key_style = !k->capturing() && keys_down_.count(cfg_.keys[size_t(i)]) ? kPressedStyle : "";
        if (k->styleSheet() != key_style) k->setStyleSheet(key_style);
    }
}

bool ConfigDialog::eventFilter(QObject* watched, QEvent* e) {
    if (watched == this && (e->type() == QEvent::WindowDeactivate || e->type() == QEvent::Hide)) keys_down_.clear();
    const bool press = e->type() == QEvent::KeyPress;
    if ((!press && e->type() != QEvent::KeyRelease) || !watched->isWidgetType() ||
        static_cast<QWidget*>(watched)->window() != this || tabs_->currentIndex() != PageControls)
        return QDialog::eventFilter(watched, e);
    auto* k = static_cast<QKeyEvent*>(e);
    const int key = k->key() == Qt::Key_Enter ? int(Qt::Key_Return) : k->key();
    if (!press) {
        if (!k->isAutoRepeat()) keys_down_.erase(key);
        return QDialog::eventFilter(watched, e);
    }
    for (auto* b : key_buttons_)
        if (b->capturing()) return QDialog::eventFilter(watched, e);
    if (std::find(cfg_.keys.begin(), cfg_.keys.end(), key) == cfg_.keys.end()) return QDialog::eventFilter(watched, e);
    keys_down_.insert(key);
    // Una tecla asignada solo se ilumina: que las flechas o el espacio no muevan ni pulsen nada
    // (salvo en la barra de zona muerta y en la lista de perfiles).
    if (qobject_cast<QSlider*>(watched) || qobject_cast<QComboBox*>(watched)) return QDialog::eventFilter(watched, e);
    return true;
}

void ConfigDialog::keyPressEvent(QKeyEvent* e) {
    if (e->key() == Qt::Key_Escape && pad_target_ != Target::None) { cancel_captures(); return; } // no cerrar la ventana
    QDialog::keyPressEvent(e);
}

QWidget* ConfigDialog::build_hotkeys_page() {
    auto* page = new QWidget(this);
    auto* outer = new QVBoxLayout(page);
    outer->addWidget(note(T("Atajos para usar el emulador solo con el mando. Pueden ser un botón o dos a la vez "
                          "(por ejemplo View + RB). Haz clic, pulsa el botón o la combinación y suelta."), page));
    auto* form = new QGridLayout();
    for (int i = 0; i < HkCount; ++i) {
        form->addWidget(new QLabel(T(kHotkeyInfo[i].name), page), i, 0);
        auto* b = new QPushButton(page);
        b->setMinimumWidth(220);
        connect(b, &QPushButton::clicked, this, [this, i] { start_pad_capture(Target::Hotkey, i); });
        hotkey_buttons_.push_back(b);
        form->addWidget(b, i, 1);
        auto* clear = new QPushButton(T("Quitar"), page);
        connect(clear, &QPushButton::clicked, this, [this, i] {
            stop_pad_capture();
            cfg_.hotkeys[i] = {PadCode::kNone, PadCode::kNone};
            refresh_buttons();
        });
        form->addWidget(clear, i, 2);
    }
    form->setColumnStretch(3, 1);
    outer->addLayout(form);
    auto* reset = new QPushButton(T("Atajos predeterminados"), page);
    connect(reset, &QPushButton::clicked, this, [this] { cfg_.hotkeys = AppConfig::default_hotkeys(); refresh_buttons(); });
    auto* row = new QHBoxLayout();
    row->addWidget(reset);
    row->addStretch(1);
    outer->addLayout(row);
    outer->addWidget(note(T("Mientras mantienes un atajo, el juego no recibe esos botones. Aun así, el primer botón "
                          "de una combinación llega un instante al juego: por eso conviene empezar con View, "
                          "que en DS y 3DS es Select y rara vez hace algo."), page));
    outer->addStretch(1);
    return page;
}

QWidget* ConfigDialog::build_audio_page() {
    auto* page = new QWidget(this);
    auto* form = new QFormLayout(page);
    auto* row = new QHBoxLayout();
    volume_ = new QSlider(Qt::Horizontal, page);
    volume_->setRange(0, 100);
    volume_->setValue(cfg_.volume);
    volume_label_ = new QLabel(page);
    volume_label_->setMinimumWidth(48);
    auto update = [this](int v) { volume_label_->setText(QString("%1 %").arg(v)); };
    connect(volume_, &QSlider::valueChanged, this, update);
    update(cfg_.volume);
    row->addWidget(volume_, 1);
    row->addWidget(volume_label_);
    form->addRow(T("Volumen"), row);
    mute_ = new QCheckBox(T("Silenciar el juego"), page);
    mute_->setChecked(cfg_.muted);
    form->addRow("", mute_);
    return page;
}

QString ConfigDialog::effective_dir(const QString& value, const char* fallback) const {
    return value.isEmpty() ? QDir::toNativeSeparators(base_dir_ + fallback) : QDir::toNativeSeparators(value);
}

QWidget* ConfigDialog::build_folders_page() {
    auto* page = new QWidget(this);
    auto* outer = new QVBoxLayout(page);
    auto* grid = new QGridLayout();
    struct Row { const char* label; QLineEdit** edit; QString* value; const char* fallback; const char* help; };
    Row rows[] = {
        {N("Juegos"), &games_edit_, &cfg_.games_dir, nullptr, N("Donde se buscan los juegos de la biblioteca.")},
        {N("Partidas guardadas"), &saves_edit_, &cfg_.saves_dir, "saves",
         N("Las partidas de los juegos (.sav de DS; Azahar guarda las de 3DS en su subcarpeta Azahar).")},
        {N("Estados guardados"), &states_edit_, &cfg_.states_dir, "states", N("Los estados de F5 / F9.")},
        {N("Sistema (BIOS)"), &system_edit_, &cfg_.system_dir, "system",
         N("Archivos de sistema que pones tú, como las BIOS de DS en la subcarpeta melonDS.")},
    };
    int r = 0;
    for (const Row& row : rows) {
        grid->addWidget(new QLabel(QString("<b>%1</b>").arg(T(row.label)), page), r, 0);
        auto* edit = new QLineEdit(page);
        edit->setReadOnly(true);
        *row.edit = edit;
        grid->addWidget(edit, r, 1);
        auto* change = new QPushButton(T("Cambiar…"), page);
        auto* open = new QPushButton(T("Abrir"), page);
        QString* value = row.value;
        const char* fallback = row.fallback;
        connect(change, &QPushButton::clicked, this, [this, value, fallback] {
            QString start = fallback ? effective_dir(*value, fallback) : *value;
            QString dir = QFileDialog::getExistingDirectory(this, T("Elegir carpeta"), start);
            if (dir.isEmpty()) return;
            *value = dir;
            refresh_buttons();
        });
        connect(open, &QPushButton::clicked, this, [this, value, fallback] {
            QString dir = fallback ? effective_dir(*value, fallback) : *value;
            if (dir.isEmpty()) return;
            QDir().mkpath(dir);
            QDesktopServices::openUrl(QUrl::fromLocalFile(dir));
        });
        grid->addWidget(change, r, 2);
        grid->addWidget(open, r, 3);
        if (fallback) {
            auto* reset = new QPushButton(T("Predeterminada"), page);
            connect(reset, &QPushButton::clicked, this, [this, value] { value->clear(); refresh_buttons(); });
            grid->addWidget(reset, r, 4);
        }
        grid->addWidget(note(T(row.help), page), r + 1, 1, 1, 4);
        r += 2;
    }
    grid->setColumnStretch(1, 1);
    outer->addLayout(grid);
    outer->addWidget(note(T("Las carpetas nuevas se usan desde el próximo juego que abras. "
                          "Los archivos que ya tengas no se mueven: cópialos tú si quieres conservarlos."), page));
    outer->addStretch(1);
    return page;
}

QWidget* ConfigDialog::build_ds_page() {
    auto* page = new QWidget(this);
    auto* outer = new QVBoxLayout(page);
    auto* form = new QFormLayout();
    ds_bios_ = new QComboBox(page);
    for (const char* name : kDsBiosNames) ds_bios_->addItem(T(name));
    ds_bios_->setCurrentIndex(cfg_.ds_bios);
    form->addRow(T("BIOS y firmware"), ds_bios_);
    ds_language_ = new QComboBox(page);
    for (const char* lang : kDsLanguageValues) {
        QString s = T(lang);
        s[0] = s[0].toUpper();
        ds_language_->addItem(s);
    }
    ds_language_->setCurrentIndex(cfg_.ds_language);
    form->addRow(T("Idioma de la consola"), ds_language_);
    ds_console_ = new QComboBox(page);
    ds_console_->addItem(T("Nintendo DS"));
    ds_console_->addItem(T("Nintendo DSi (necesita tus archivos de DSi)"));
    ds_console_->setCurrentIndex(cfg_.ds_dsi ? 1 : 0);
    ds_console_->setToolTip(T("El modo DSi sirve para juegos DSiWare y las mejoras de DSi de algunos juegos.\n"
                            "Si faltan archivos, se arranca como DS."));
    form->addRow(T("Consola"), ds_console_);
    outer->addLayout(form);
    outer->addWidget(note(T("El idioma se usa con el firmware generado (las BIOS libres). Con tu propio firmware "
                          "se respeta el idioma que tenga. Los juegos con un solo idioma no cambian."), page));

    auto* box = new QGroupBox(T("Tus archivos de la consola"), page);
    auto* bl = new QVBoxLayout(box);
    ds_status_ = new QLabel(box);
    ds_status_->setTextFormat(Qt::RichText);
    ds_status_->setWordWrap(true);
    bl->addWidget(ds_status_);
    auto* open = new QPushButton(T("Abrir la carpeta de las BIOS"), box);
    connect(open, &QPushButton::clicked, this, [this] {
        QString dir = effective_dir(cfg_.system_dir, "system") + QDir::separator() + "melonDS";
        QDir().mkpath(dir);
        QDesktopServices::openUrl(QUrl::fromLocalFile(dir));
    });
    auto* row = new QHBoxLayout();
    row->addWidget(open);
    auto* recheck = new QPushButton(T("Comprobar de nuevo"), box);
    connect(recheck, &QPushButton::clicked, this, &ConfigDialog::refresh_ds_status);
    row->addWidget(recheck);
    row->addStretch(1);
    bl->addLayout(row);
    bl->addWidget(note(T("Las de DS son opcionales: las BIOS libres de melonDS funcionan con casi todos los juegos. "
                       "El modo DSi necesita además los archivos de una DSi (no hay versión libre). "
                       "Todos deben ser copias de tu propia consola."), box));
    outer->addWidget(box);
    outer->addWidget(note(T("Estos ajustes se aplican al abrir un juego de DS."), page));
    outer->addStretch(1);
    return page;
}

void ConfigDialog::refresh_ds_status() {
    QDir dir(effective_dir(cfg_.system_dir, "system") + QDir::separator() + "melonDS");
    struct File { const char* name; qint64 size; } files[] = {
        {"bios9.bin", 4096}, {"bios7.bin", 16384}, {"firmware.bin", -1},
        {"bios9i.bin", 65536}, {"bios7i.bin", 65536}, {"dsi_firmware.bin", -1}, {"dsi_nand.bin", -2}};
    QString html = QString(T("Carpeta: %1<br>")).arg(QDir::toNativeSeparators(dir.absolutePath()).toHtmlEscaped());
    int found = 0, found_dsi = 0, i = 0;
    for (const File& f : files) {
        if (i == 3) html += T("<br><i>Para el modo DSi (además de bios9 y bios7):</i><br>");
        QFileInfo fi(dir.filePath(f.name));
        bool ok = fi.isFile() && (f.size == -2 ? fi.size() >= 200 * 1024 * 1024
                                  : f.size < 0 ? fi.size() >= 128 * 1024 : fi.size() == f.size);
        (i < 3 ? found : found_dsi) += ok;
        ++i;
        html += QString(T("%1 %2%3<br>"))
                    .arg(ok ? QString("<span style='color:#2e9d4a'>✔</span>") : QString("<span style='color:#c0392b'>✘</span>"),
                         f.name, fi.isFile() && !ok ? T(" (tamaño incorrecto)") : "");
    }
    html += found == 3 ? T("<br><b>DS: están las tres, se usarán si eliges «Usar las mías».</b>")
                       : T("<br><b>DS: faltan archivos, se usarán las BIOS libres.</b>");
    html += found_dsi == 4 && found >= 2 ? T("<br><b>DSi: listo.</b>")
                                         : T("<br><b>DSi: faltan archivos, los juegos se abrirán en modo DS.</b>");
    ds_status_->setText(html);
}

void ConfigDialog::refresh_buttons() {
    for (int i = 0; i < CtlCount; ++i) {
        if (!key_buttons_[i]->capturing()) key_buttons_[i]->setText(QString::fromUtf8("⌨  ") + key_name(cfg_.keys[i]));
        if (!(pad_target_ == Target::Control && pad_index_ == i)) pad_buttons_[i]->setText(QString::fromUtf8("🎮  ") + pad_code_name(cfg_.pad[i]));
    }
    dead_left_->setValue(cfg_.dead_left);
    dead_right_->setValue(cfg_.dead_right);
    for (int i = 0; i < HkCount; ++i)
        if (!(pad_target_ == Target::Hotkey && pad_index_ == i)) hotkey_buttons_[i]->setText(hotkey_name(cfg_.hotkeys[i]));
    auto show = [this](QLineEdit* e, const QString& v, const char* fb) {
        e->setText(fb ? effective_dir(v, fb) : QDir::toNativeSeparators(v));
    };
    show(games_edit_, cfg_.games_dir, nullptr);
    show(saves_edit_, cfg_.saves_dir, "saves");
    show(states_edit_, cfg_.states_dir, "states");
    show(system_edit_, cfg_.system_dir, "system");
    refresh_ds_status();
}

// ---- Captura del mando

void ConfigDialog::start_pad_capture(Target target, int index) {
    stop_pad_capture();
    for (auto* kb : key_buttons_) kb->stop_capture();
    if (!input_.has_pad()) {
        set_status(T("Conecta un mando para asignar sus botones."));
        refresh_buttons();
        return;
    }
    pad_target_ = target;
    pad_index_ = index;
    pad_waiting_release_ = true;
    pad_seen_.clear();
    pad_clock_.start();
    QPushButton* b = target == Target::Control ? pad_buttons_[index] : hotkey_buttons_[index];
    b->setText(target == Target::Control ? T("Pulsa un botón…") : T("Pulsa el botón o la combinación…"));
    set_status(T("Esperando el mando (6 segundos)…"));
    refresh_buttons();
    pad_timer_.start();
}

void ConfigDialog::stop_pad_capture() {
    pad_timer_.stop();
    pad_target_ = Target::None;
    pad_index_ = -1;
}

void ConfigDialog::pad_tick() {
    input_.poll_pad();
    if (pad_clock_.elapsed() > kCaptureTimeoutMs) {
        auto_ = Auto::None;
        stop_pad_capture();
        set_status(T("No se pulsó nada: sin cambios."));
        refresh_buttons();
        return;
    }
    std::vector<int> codes = input_.active_codes();
    if (pad_waiting_release_) { // empezar con todo suelto (p. ej. el botón A que hizo clic)
        if (codes.empty()) pad_waiting_release_ = false;
        return;
    }
    if (pad_target_ == Target::Control) {
        if (codes.empty()) return;
        int code = codes.front();
        for (int j = 0; j < CtlCount; ++j)
            if (j != pad_index_ && cfg_.pad[j] == code) {
                cfg_.pad[j] = PadCode::kNone;
                if (auto_ == Auto::None) set_status(QString(T("%1 estaba en «%2»: ese botón queda sin asignar en el mando."))
                               .arg(pad_code_name(code), T(kControlInfo[j].name)));
            }
        if (status_->text() == T("Esperando el mando (6 segundos)…")) set_status(QString());
        cfg_.pad[pad_index_] = code;
        stop_pad_capture();
        refresh_buttons();
        if (auto_ == Auto::Pad) { ++auto_step_; next_auto(); }
        return;
    }
    // Atajo: se recogen los botones (hasta dos, en el orden en que se pulsan) hasta soltarlo todo.
    for (int c : codes)
        if (pad_seen_.size() < 2 && std::find(pad_seen_.begin(), pad_seen_.end(), c) == pad_seen_.end())
            pad_seen_.push_back(c);
    if (codes.empty() && !pad_seen_.empty()) {
        std::array<int, 2> combo{pad_seen_[0], pad_seen_.size() > 1 ? pad_seen_[1] : PadCode::kNone};
        cfg_.hotkeys[pad_index_] = combo;
        set_status(QString());
        for (int j = 0; j < HkCount; ++j)
            if (j != pad_index_ && cfg_.hotkeys[j] == combo) {
                cfg_.hotkeys[j] = {PadCode::kNone, PadCode::kNone};
                set_status(QString(T("Esa combinación estaba en «%1»: ese atajo queda sin asignar."))
                               .arg(T(kHotkeyInfo[j].name)));
            }
        stop_pad_capture();
        refresh_buttons();
    }
}
