// Biblioteca: pestañas por consola, juego destacado, cuadrícula o lista de portadas.
#pragma once

#include <QDateTime>
#include <QImage>
#include <QList>
#include <QWidget>

class QButtonGroup;
class QComboBox;
class QLabel;
class QLineEdit;
class QListView;
class QMenu;
class QPushButton;
class QSettings;
class QSortFilterProxyModel;
class QStackedLayout;
class QStandardItemModel;
class QToolButton;
class HeroWidget;
class GameFilter;
class GameDelegate;

struct LibraryGame {
    QString path;
    QString console;      // "DS", "3DS"
    QString title;        // nombre oficial (del juego) o, si no lo trae, el del archivo
    QString subtitle;
    QString publisher;
    QString version;      // "Actualizado a 7.0.0  ·  con DLC"; vacío si no se sabe
    QImage icon;          // el icono que trae el juego
    QImage cover;         // portada puesta por el usuario (puede faltar)
    qint64 seconds = 0;   // tiempo jugado
    QDateTime last_played;
};

// Colores de la interfaz.
namespace Theme {
QColor console_color(const QString& console);
QColor accent();
QColor background();
QString played_text(qint64 seconds);       // "3 h 12 min" / "Sin jugar"
QString last_played_text(const QDateTime& when);
} // namespace Theme

// Opciones del menú de un juego que resuelve la ventana principal.
enum class GameAction { Settings, Cheats, InstallCia, OpenSaves, OpenAllSaves, OpenBackups, Shortcut, CopyId, Uninstall, Remove };

class LibraryPage : public QWidget {
    Q_OBJECT
public:
    LibraryPage(QSettings& settings, QWidget* parent = nullptr);

    void set_games(const QList<LibraryGame>& games, const QString& folder);
    void select(const QString& path);
    QString selected_path() const;
    void focus_list();
    void show_note(const QString& text); // unos segundos en el sitio del contador

    // Mando: mover la selección, cambiar de pestaña, jugar.
    void pad_move(int key);       // Qt::Key_Up/Down/Left/Right
    void pad_tab(int delta);
    void pad_accept();
    void pad_favorite();          // Y: marcar o quitar de favoritos

    void set_couch(bool on);      // modo sofá: tarjetas grandes y ayuda para el mando
    bool is_favorite(const QString& path) const;
    void toggle_favorite(const QString& path);

signals:
    void launch_requested(const QString& path);
    void choose_folder_requested();
    void reload_requested();
    void set_cover_requested(const QString& path);
    void remove_cover_requested(const QString& path);
    void open_folder_requested(const QString& path);
    void game_action_requested(const QString& path, GameAction action);

protected:
    bool eventFilter(QObject* obj, QEvent* e) override;

private:
    void apply_view_settings();
    void update_hero();
    void update_count();
    QMenu* game_menu(const QString& path);
    void fill_game_menu(QMenu* menu, const QString& path);

    QSettings& settings_;
    QStandardItemModel* model_ = nullptr;
    GameFilter* filter_ = nullptr;
    GameDelegate* delegate_ = nullptr;
    QListView* view_ = nullptr;
    HeroWidget* hero_ = nullptr;
    QButtonGroup* tabs_ = nullptr;
    QLineEdit* search_ = nullptr;
    QComboBox* sort_ = nullptr;
    QComboBox* size_ = nullptr;
    QToolButton* grid_button_ = nullptr;
    QToolButton* list_button_ = nullptr;
    QLabel* count_ = nullptr;
    QLabel* empty_ = nullptr;
    QPushButton* empty_button_ = nullptr;
    QWidget* empty_box_ = nullptr;
    QStackedLayout* body_ = nullptr;
    QString folder_;
    QLabel* hint_ = nullptr;
    QLabel* pad_hint_ = nullptr;
    bool couch_ = false;
};
