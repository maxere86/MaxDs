// Trucos: Action Replay (DS) y Gateway (3DS). Se guardan por juego en trucos/<juego>.txt con
// el formato de Azahar ([Nombre], *activado, líneas "XXXXXXXX YYYYYYYY"); también se pueden
// importar los .mch de melonDS y los .txt de Azahar/Citra.
#pragma once

#include <QDialog>
#include <QList>
#include <QString>

class QLabel;
class QLineEdit;
class QListWidget;
class QListWidgetItem;
class QPlainTextEdit;
class QPushButton;

struct CheatEntry {
    QString name;
    bool enabled = false;
    QString code; // líneas "XXXXXXXX YYYYYYYY"
    bool operator==(const CheatEntry&) const = default;
};

QList<CheatEntry> read_cheat_file(const QString& path);
bool write_cheat_file(const QString& path, const QList<CheatEntry>& cheats);
// Deja el código como líneas "XXXXXXXX YYYYYYYY". Devuelve false (y `error`) si no es válido.
bool normalize_cheat_code(const QString& text, QString& out, QString& error);

// Lista de trucos y editor. Se usa en su propia ventana y en las propiedades de los juegos de 3DS.
class CheatsEditor : public QWidget {
    Q_OBJECT
public:
    // `start_new`: si no hay ninguno, empezar ya con uno nuevo.
    CheatsEditor(const QList<CheatEntry>& cheats, const QString& console, bool start_new, QWidget* parent = nullptr);
    QList<CheatEntry> cheats() const { return cheats_; }
    // Ordena los códigos y quita los vacíos. false = hay uno con un error (queda seleccionado).
    bool validate();

private:
    void rebuild_list(int select);
    void show_current();
    void store_current();
    void add_cheat();
    void remove_cheat();
    void import_file();

    QList<CheatEntry> cheats_;
    int current_ = -1;
    bool loading_ = false;
    QListWidget* list_ = nullptr;
    QLineEdit* name_ = nullptr;
    QPlainTextEdit* code_ = nullptr;
    QLabel* status_ = nullptr;
    QPushButton* remove_ = nullptr;
};

class CheatsDialog : public QDialog {
    Q_OBJECT
public:
    CheatsDialog(const QList<CheatEntry>& cheats, const QString& console, const QString& game,
                 QWidget* parent = nullptr);
    QList<CheatEntry> cheats() const { return editor_->cheats(); }

protected:
    void accept() override;

private:
    CheatsEditor* editor_ = nullptr;
};
