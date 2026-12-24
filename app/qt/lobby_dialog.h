// Lista de salas públicas de 3DS para elegir una. Azahar no tiene lista oficial: la da un servicio de terceros
// con el mismo formato que usan Citra y Azahar (GET <servidor>/lobby). Solo se consulta con esta ventana abierta,
// y no se envía nada de la persona ni se publican sus salas.
#pragma once

#include <QDialog>
#include <QList>
#include <QString>

class QCheckBox;
class QLabel;
class QLineEdit;
class QNetworkAccessManager;
class QNetworkReply;
class QPushButton;
class QSettings;
class QTreeWidget;

struct PublicRoom {
    QString name, description, game, address; // address: "ip:puerto"
    int players = 0, max = 0;
    bool password = false;
    QString search; // todo lo anterior y los juegos abiertos, en minúsculas y sin acentos
    static QList<PublicRoom> parse(const QByteArray& json, bool* ok); // las que se pueden usar, con más gente primero
};

class LobbyDialog : public QDialog {
    Q_OBJECT
public:
    explicit LobbyDialog(QSettings& settings, QWidget* parent = nullptr);
    PublicRoom chosen() const { return chosen_; }

    void test_choose(const QString& capture); // pruebas: foto y entrar en la primera sin contraseña

private:
    void refresh();
    void finished(QNetworkReply* reply);
    void show_rooms();
    void change_server();

    QSettings& settings_;
    QNetworkAccessManager* net_ = nullptr;
    QNetworkReply* reply_ = nullptr;
    QList<PublicRoom> rooms_;
    PublicRoom chosen_;
    QLineEdit* search_ = nullptr;
    QCheckBox *open_ = nullptr, *people_ = nullptr;
    QTreeWidget* list_ = nullptr;
    QLabel* status_ = nullptr;
    QPushButton *join_ = nullptr, *refresh_ = nullptr;
};
