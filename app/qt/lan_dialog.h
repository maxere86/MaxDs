// Jugar en DS con un móvil u otro PC de la misma red Wi-Fi: elegir entre crear la partida o unirse a una.
// La conexión la hace el núcleo al abrir el juego (cores/melonds_libretro/lan_mp.cpp); aquí solo se buscan partidas.
#pragma once

#include <QDialog>
#include <QMap>
#include <QString>
#include <QTimer>

class QLabel;
class QLineEdit;
class QListWidget;
class QPushButton;
class QUdpSocket;

class LanDialog : public QDialog {
    Q_OBJECT
public:
    LanDialog(const QString& last_address, QWidget* parent = nullptr);
    // Tras aceptar: vacía = crear la partida; si no, a cuál unirse ("ip:puerto").
    QString address() const { return address_; }

    void test_join_first(); // pruebas: como pulsar «Unirse a la elegida»

private:
    void search();
    void read_answers();
    void refresh();
    void join_typed();

    struct Game { QString text; quint32 session = 0; qint64 heard = 0; bool full = false; };
    QMap<QString, Game> games_; // por dirección
    QString address_;
    QUdpSocket* socket_ = nullptr;
    QTimer timer_;
    QListWidget* list_ = nullptr;
    QLineEdit* edit_ = nullptr;
    QLabel *searching_ = nullptr, *error_ = nullptr;
    QPushButton* join_ = nullptr;
};
