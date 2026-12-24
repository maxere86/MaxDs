// Propiedades de un juego (DS o 3DS), al estilo de Citra: datos del juego a la izquierda y sus
// ajustes en pestañas a la derecha. Cada opción puede usar la configuración global o una propia.
#pragma once

#include <QDialog>
#include <QImage>
#include <functional>
#include <map>
#include <string>
#include <vector>

#include "cheats.h"
#include "emu_session.h"

class QFormLayout;
class QTabWidget;

class GameProperties : public QDialog {
    Q_OBJECT
public:
    struct Info {
        QImage icon;
        QString console; // "DS" o "3DS"
        QString name, id, format, size, path;
        QString version, update, dlc; // actualización y DLC: solo 3DS
    };
    // `global` = opciones del núcleo con los valores generales; `own` = solo las que el juego cambia.
    GameProperties(const Info& info, const EmuSession::OptionList& global,
                   const std::map<std::string, std::string>& own, const QList<CheatEntry>& cheats,
                   QWidget* parent = nullptr);

    std::map<std::string, std::string> own_options() const; // solo las que no usan la global
    QList<CheatEntry> cheats() const { return cheats_->cheats(); }
    QTabWidget* tabs() const { return tabs_; }

    // El filtro de imagen no es del núcleo, sino de larpDs+: viaja en las mismas listas con esta clave.
    static const char* const kFilterKey;

protected:
    void accept() override;

private:
    QWidget* build_info(const Info& info);
    QWidget* build_page(const char* page);
    void add_option(QFormLayout* form, const std::string& key, const QString& name);
    void add_speed(QFormLayout* form, const std::string& key, const QString& name);

    struct Field {
        std::function<std::string()> value; // "" = usa la global
        std::function<void()> reset;
    };
    const EmuSession::OptionList& global_;
    std::map<std::string, std::string> own_;
    std::map<std::string, Field> fields_;
    QTabWidget* tabs_ = nullptr;
    CheatsEditor* cheats_ = nullptr;
};
