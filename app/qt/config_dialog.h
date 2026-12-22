// Ventana de Configuración: controles, atajos del mando, audio, carpetas y DS.
#pragma once

#include <QDialog>
#include <QElapsedTimer>
#include <QPushButton>
#include <QTimer>
#include <set>
#include <vector>

#include "app_config.h"

class Input;
class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QSlider;
class QTabWidget;
class QTimer;

// Botón que, al pulsarlo, espera una tecla y la asigna.
class KeyCaptureButton : public QPushButton {
    Q_OBJECT
public:
    explicit KeyCaptureButton(QWidget* parent = nullptr) : QPushButton(parent) {}
    void start_capture();
    void stop_capture();
    bool capturing() const { return capturing_; }
signals:
    void key_captured(int key);  // 0 = borrar
    void capture_cancelled();
protected:
    bool event(QEvent* e) override;
    void focusOutEvent(QFocusEvent* e) override;
private:
    bool capturing_ = false;
};

class ConfigDialog : public QDialog {
    Q_OBJECT
public:
    enum Page { PageControls, PageHotkeys, PageAudio, PageFolders, PageDs };

    ConfigDialog(const AppConfig& config, Input& input, const QString& base_dir, QWidget* parent = nullptr);
    void show_page(Page page);
    const AppConfig& config() const { return cfg_; }

private:
    QWidget* build_controls_page();
    QWidget* build_hotkeys_page();
    QWidget* build_audio_page();
    QWidget* build_folders_page();
    QWidget* build_ds_page();

    void refresh_buttons();
    void refresh_ds_status();
    void set_status(const QString& text);

    // Pestaña Controles
    QWidget* build_control_cell(int control, const char* name);
    QWidget* build_profile_bar();
    QSlider* build_dead_zone(class QVBoxLayout* layout, int AppConfig::*field);
    void refresh_profiles();
    void change_profile(int index);
    QString ask_profile_name(const QString& title, const QString& text);
    void start_key_capture(int control);
    void key_done(int control, int key);
    // "Asignar todo": pide los botones uno detrás de otro.
    enum class Auto { None, Keys, Pad };
    void start_auto(Auto what);
    void next_auto();
    void cancel_captures();
    void light_pressed();

    // Captura del mando
    enum class Target { None, Control, Hotkey };
    void start_pad_capture(Target target, int index);
    void stop_pad_capture();
    void pad_tick();

    QString effective_dir(const QString& value, const char* fallback) const;

protected:
    void keyPressEvent(QKeyEvent* e) override;
    bool eventFilter(QObject* watched, QEvent* e) override; // teclas pulsadas, para iluminar su casilla

private:
    AppConfig cfg_;
    Input& input_;
    QString base_dir_;

    QTabWidget* tabs_ = nullptr;
    QLabel* status_ = nullptr;
    QLabel* pad_label_ = nullptr;
    QComboBox* profile_box_ = nullptr;
    QPushButton* profile_remove_ = nullptr;
    QSlider *dead_left_ = nullptr, *dead_right_ = nullptr;
    Auto auto_ = Auto::None;
    int auto_step_ = 0;
    std::set<int> keys_down_;
    std::vector<KeyCaptureButton*> key_buttons_;
    std::vector<QPushButton*> pad_buttons_;
    std::vector<QPushButton*> hotkey_buttons_;
    QSlider* volume_ = nullptr;
    QLabel* volume_label_ = nullptr;
    QCheckBox* mute_ = nullptr;
    QLineEdit *games_edit_ = nullptr, *saves_edit_ = nullptr, *states_edit_ = nullptr, *system_edit_ = nullptr;
    QComboBox *ds_bios_ = nullptr, *ds_language_ = nullptr, *ds_console_ = nullptr;
    QLabel* ds_status_ = nullptr;

    QTimer pad_timer_;
    QElapsedTimer pad_clock_;
    Target pad_target_ = Target::None;
    int pad_index_ = -1;
    bool pad_waiting_release_ = false;
    std::vector<int> pad_seen_;
};
