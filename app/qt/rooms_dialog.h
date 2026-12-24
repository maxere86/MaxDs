// Salas de 3DS: el inalámbrico local de los juegos por internet o red local (salas de Azahar).
#pragma once

#include <QDialog>
#include <QString>
#include <QStringList>
#include <functional>

class QGroupBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QPlainTextEdit;
class QPushButton;
class QSettings;
class QSpinBox;
class QStackedWidget;

// Lo que cuenta el núcleo (EmuSession::room_poll), ya separado.
struct RoomStatus {
    enum State { Outside, Joining, Inside } state = Outside;
    bool hosting = false;
    QString name;
    int slots_total = 0;
    struct Member { QString nickname, game; };
    QList<Member> members;
    QStringList messages; // chat y avisos nuevos, ya traducidos
    QString error;        // último error nuevo ("" si no hubo)
    static RoomStatus parse(const QString& text);
};

class RoomsDialog : public QDialog {
    Q_OBJECT
public:
    static constexpr int kDefaultPort = 24872;
    // Separa "dirección" o "dirección:puerto". false si no es válida.
    static bool parse_address(const QString& text, QString& host, int& port);

    static QStringList local_addresses(); // las de este PC en su red

    enum Page { Create, Join };
    void set_page(Page page); // qué se ofrece fuera de una sala

    RoomsDialog(QSettings& settings, QWidget* parent = nullptr);
    void browse(); // elegir en la lista de salas públicas
    void update_status(const RoomStatus& status, bool game_ready);

    // Pruebas: rellena los campos y pulsa el botón. Solo números = crear en ese puerto; "lista" = salas públicas; si no, entrar.
    void test_start(const QString& target);

    std::function<bool(const QString& nick, const QString& name, int port, const QString& password, int slots_total)> host;
    std::function<bool(const QString& nick, const QString& address, int port, const QString& password)> join;
    std::function<void()> leave;
    std::function<void(const QString&)> say;

private:
    void start(bool hosting);
    void show_error(const QString& text);

    QSettings& settings_;
    RoomStatus::State state_ = RoomStatus::Outside;
    QStackedWidget* stack_ = nullptr;
    QGroupBox *join_box_ = nullptr, *host_box_ = nullptr;
    Page page_ = Join;
    QLabel *status_ = nullptr, *room_ = nullptr, *share_ = nullptr, *help_ = nullptr;
    QLineEdit *nick_ = nullptr, *address_ = nullptr, *join_password_ = nullptr;
    QLineEdit *room_name_ = nullptr, *host_password_ = nullptr, *message_ = nullptr;
    QSpinBox *port_ = nullptr, *slots_ = nullptr;
    QPushButton *join_button_ = nullptr, *host_button_ = nullptr;
    QListWidget* members_ = nullptr;
    QPlainTextEdit* chat_ = nullptr;
    int shared_port_ = kDefaultPort;
};
