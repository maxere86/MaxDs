// Estado en Discord ("Jugando a larpDs+ · Pokémon Platino"). Habla con la aplicación de Discord del
// PC por su tubería local (\\.\pipe\discord-ipc-N); no usa internet ni la cuenta del usuario.
// Si Discord no está abierto no hace nada, y vuelve a probar de vez en cuando.
#pragma once

#include <QByteArray>
#include <QObject>
#include <QString>
#include <QTimer>

class QLocalSocket;

class DiscordPresence : public QObject {
    Q_OBJECT
public:
    explicit DiscordPresence(QObject* parent = nullptr);
    ~DiscordPresence() override;

    void set_enabled(bool on);
    // image: dirección https de la portada (o vacío para el logo de larpDs+).
    void set_playing(const QString& title, const QString& console, const QString& image);
    void clear();

private:
    void connect_pipe();
    void send_frame(int opcode, const QByteArray& json);
    void send_activity();
    void on_ready_read();

    QLocalSocket* socket_ = nullptr;
    QTimer retry_;
    bool enabled_ = true;
    bool ready_ = false;     // handshake aceptado
    bool playing_ = false;
    QString title_, console_, image_;
    qint64 start_ = 0;       // segundos Unix
    QByteArray buffer_;
    int nonce_ = 0;
};
