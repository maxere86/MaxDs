#include "discord.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalSocket>
#include <QtEndian>
#include <cstdio>

#include "maxds_version.h"

namespace {

// Identificador de la aplicación "larpDs+" en el portal de desarrolladores de Discord (es público).
const char* kClientId = MAXDS_DISCORD_ID;

enum Opcode { Handshake = 0, Frame = 1, Close = 2 };

} // namespace

DiscordPresence::DiscordPresence(QObject* parent) : QObject(parent) {
    retry_.setInterval(30000);
    connect(&retry_, &QTimer::timeout, this, &DiscordPresence::connect_pipe);
}

DiscordPresence::~DiscordPresence() {
    if (socket_ && ready_) {
        clear();
        socket_->flush();
    }
}

void DiscordPresence::set_enabled(bool on) {
    if (enabled_ == on) return;
    enabled_ = on;
    if (!on) {
        if (ready_) { send_activity(); socket_->flush(); } // con enabled_ = false borra el estado
        retry_.stop();
        if (socket_) socket_->abort();
        ready_ = false;
    } else if (playing_) {
        connect_pipe();
    }
}

void DiscordPresence::set_playing(const QString& title, const QString& console, const QString& image) {
    title_ = title;
    console_ = console;
    image_ = image;
    start_ = QDateTime::currentSecsSinceEpoch();
    playing_ = true;
    if (!enabled_ || qstrlen(kClientId) == 0) return;
    if (ready_) send_activity();
    else connect_pipe();
}

void DiscordPresence::clear() {
    playing_ = false;
    if (ready_) send_activity();
}

void DiscordPresence::connect_pipe() {
    if (!enabled_ || ready_ || qstrlen(kClientId) == 0) return;
    if (!socket_) {
        socket_ = new QLocalSocket(this);
        connect(socket_, &QLocalSocket::readyRead, this, &DiscordPresence::on_ready_read);
        connect(socket_, &QLocalSocket::disconnected, this, [this] {
            ready_ = false;
            if (enabled_ && playing_) retry_.start();
        });
    }
    // Discord abre la primera tubería libre entre discord-ipc-0 y discord-ipc-9.
    for (int i = 0; i < 10; ++i) {
        socket_->abort();
        socket_->connectToServer(QString("discord-ipc-%1").arg(i));
        if (socket_->waitForConnected(200)) {
            buffer_.clear();
            send_frame(Handshake, QJsonDocument(QJsonObject{{"v", 1}, {"client_id", kClientId}}).toJson(QJsonDocument::Compact));
            retry_.stop();
            return;
        }
    }
    if (playing_) retry_.start(); // Discord cerrado: se vuelve a mirar en 30 s
}

void DiscordPresence::send_frame(int opcode, const QByteArray& json) {
    QByteArray frame(8, 0);
    qToLittleEndian<qint32>(opcode, frame.data());
    qToLittleEndian<qint32>(qint32(json.size()), frame.data() + 4);
    socket_->write(frame + json);
}

void DiscordPresence::send_activity() {
    QJsonObject args{{"pid", qint64(QCoreApplication::applicationPid())}};
    if (playing_ && enabled_) {
        QJsonObject assets{{"large_image", image_.isEmpty() ? QString("logo") : image_},
                           {"large_text", title_},
                           {"small_image", "logo"},
                           {"small_text", "larpDs+ " MAXDS_VERSION}};
        args["activity"] = QJsonObject{{"details", title_.left(120)},
                                       {"state", console_},
                                       {"timestamps", QJsonObject{{"start", start_}}},
                                       {"assets", assets}};
    } // sin "activity": Discord quita el estado
    QJsonObject msg{{"cmd", "SET_ACTIVITY"}, {"args", args}, {"nonce", QString::number(++nonce_)}};
    send_frame(Frame, QJsonDocument(msg).toJson(QJsonDocument::Compact));
}

void DiscordPresence::on_ready_read() {
    buffer_ += socket_->readAll();
    while (buffer_.size() >= 8) {
        qint32 op = qFromLittleEndian<qint32>(buffer_.constData());
        qint32 len = qFromLittleEndian<qint32>(buffer_.constData() + 4);
        if (len < 0 || buffer_.size() < 8 + len) return;
        QJsonObject obj = QJsonDocument::fromJson(buffer_.mid(8, len)).object();
        buffer_.remove(0, 8 + len);
        if (op == Close) { socket_->abort(); return; }
        if (obj.value("evt").toString() == "READY") {
            ready_ = true;
            std::printf("Discord: conectado\n");
            if (playing_) send_activity();
        } else if (obj.value("cmd").toString() == "SET_ACTIVITY" && obj.value("evt").isNull()) {
            std::printf("Discord: estado %s\n", obj.value("data").isObject() ? "puesto" : "quitado");
        } else if (obj.value("evt").toString() == "ERROR") {
            std::printf("Discord: %s\n", qPrintable(obj.value("data").toObject().value("message").toString()));
        }
    }
}
