#include "rooms_dialog.h"

#include <QAbstractSocket>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHostAddress>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QNetworkInterface>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QRegularExpressionValidator>
#include <QSettings>
#include <QSpinBox>
#include <QStackedWidget>
#include <QTimer>
#include <QVBoxLayout>
#include "lobby_dialog.h"
#include "tr.h"

namespace {

QString error_text(const QString& code) {
    if (code == "CouldNotConnect")
        return T("No se pudo conectar. Revisa la dirección y que quien creó la sala tenga el puerto abierto en su router.");
    if (code == "WrongPassword") return T("La contraseña de la sala no es correcta.");
    if (code == "NameCollision") return T("Ese apodo no vale o ya lo usa otra persona en la sala.");
    if (code == "RoomIsFull") return T("La sala está llena.");
    if (code == "WrongVersion") return T("La sala usa otra versión: todos tienen que usar una versión compatible del emulador.");
    if (code == "ConsoleIdCollision" || code == "MaxCollision")
        return T("Ya hay en la sala una consola igual que la tuya. Pasa si los dos usáis una copia de la misma carpeta «saves».");
    if (code == "HostKicked" || code == "HostBanned") return T("Quien creó la sala te ha echado.");
    if (code == "LostConnection") return T("Se cerró la sala o se perdió la conexión.");
    return T("No se pudo entrar en la sala.");
}

} // namespace

// Direcciones de este PC en la red de casa, para compartirlas con quien esté en la misma.
QStringList RoomsDialog::local_addresses() {
    QStringList out;
    for (const QNetworkInterface& card : QNetworkInterface::allInterfaces()) {
        const auto flags = card.flags();
        if (!flags.testFlag(QNetworkInterface::IsRunning) || flags.testFlag(QNetworkInterface::IsLoopBack)) continue;
        if (card.type() != QNetworkInterface::Ethernet && card.type() != QNetworkInterface::Wifi) continue;
        // Las redes de máquinas virtuales no llegan a otros PC.
        static const QRegularExpression virtual_card("vmware|virtualbox|vethernet|hyper-v|wsl", QRegularExpression::CaseInsensitiveOption);
        if (card.humanReadableName().contains(virtual_card)) continue;
        for (const QNetworkAddressEntry& e : card.addressEntries())
            if (e.ip().protocol() == QAbstractSocket::IPv4Protocol && !e.ip().isLinkLocal()) out << e.ip().toString();
    }
    return out;
}

RoomStatus RoomStatus::parse(const QString& text) {
    RoomStatus s;
    for (const QString& line : text.split('\n', Qt::SkipEmptyParts)) {
        const QStringList f = line.split('\t');
        const QString kind = f[0], a = f.value(1), b = f.value(2);
        if (kind == "estado") {
            s.state = a == "dentro" ? Inside : a == "entrando" ? Joining : Outside;
            s.hosting = b == "1";
        } else if (kind == "sala") {
            s.name = a;
            s.slots_total = b.toInt();
        } else if (kind == "miembro") {
            s.members.append({a, b});
        } else if (kind == "chat") {
            s.messages << a + ": " + b;
        } else if (kind == "aviso") {
            const int type = a.toInt();
            if (type == 1) s.messages << QString(T("%1 ha entrado en la sala")).arg(b);
            else if (type == 2) s.messages << QString(T("%1 ha salido de la sala")).arg(b);
            else if (type == 3 || type == 4) s.messages << QString(T("%1 ha sido expulsado de la sala")).arg(b);
        } else if (kind == "error") {
            s.error = error_text(a);
        }
    }
    return s;
}

bool RoomsDialog::parse_address(const QString& text, QString& host, int& port) {
    static const QRegularExpression pattern("^([A-Za-z0-9]([A-Za-z0-9.-]{0,251}[A-Za-z0-9])?)(?::(\\d{1,5}))?$");
    const auto m = pattern.match(text.trimmed());
    if (!m.hasMatch()) return false;
    host = m.captured(1);
    port = m.captured(3).isEmpty() ? kDefaultPort : m.captured(3).toInt();
    return port >= 1 && port <= 65535;
}

RoomsDialog::RoomsDialog(QSettings& settings, QWidget* parent) : QDialog(parent), settings_(settings) {
    setWindowTitle(T("Salas de 3DS"));
    setMinimumWidth(460);
    auto* root = new QVBoxLayout(this);
    status_ = new QLabel;
    status_->setWordWrap(true);
    root->addWidget(status_);
    stack_ = new QStackedWidget;
    root->addWidget(stack_);

    // ---- Fuera de una sala
    auto* outside = new QWidget;
    auto* out = new QVBoxLayout(outside);
    out->setContentsMargins(0, 0, 0, 0);
    auto* me = new QFormLayout;
    nick_ = new QLineEdit(settings_.value("salas/apodo").toString());
    nick_->setMaxLength(20);
    nick_->setValidator(new QRegularExpressionValidator(QRegularExpression("[ a-zA-Z0-9._-]{0,20}"), nick_));
    nick_->setPlaceholderText(T("De 4 a 20 letras sin acentos o números"));
    me->addRow(T("Tu apodo:"), nick_);
    out->addLayout(me);

    auto* join_box = join_box_ = new QGroupBox(T("Entrar en una sala"));
    auto* jf = new QFormLayout(join_box);
    address_ = new QLineEdit(settings_.value("salas/direccion").toString());
    address_->setPlaceholderText(QString("203.0.113.7:%1").arg(kDefaultPort));
    join_password_ = new QLineEdit;
    join_password_->setEchoMode(QLineEdit::Password);
    join_password_->setPlaceholderText(T("Vacía si no tiene"));
    join_button_ = new QPushButton(T("Entrar"));
    jf->addRow(T("Dirección:"), address_);
    jf->addRow(T("Contraseña:"), join_password_);
    jf->addRow(join_button_);
    auto* browse_button = new QPushButton(T("Buscar salas públicas…"));
    browse_button->setAutoDefault(false);
    connect(browse_button, &QPushButton::clicked, this, &RoomsDialog::browse);
    jf->addRow(browse_button);
    out->addWidget(join_box);

    auto* host_box = host_box_ = new QGroupBox(T("Crear una sala"));
    auto* hf = new QFormLayout(host_box);
    room_name_ = new QLineEdit(settings_.value("salas/nombre").toString());
    room_name_->setMaxLength(50);
    room_name_->setPlaceholderText(T("Mi sala"));
    host_password_ = new QLineEdit;
    host_password_->setEchoMode(QLineEdit::Password);
    host_password_->setPlaceholderText(T("Opcional"));
    slots_ = new QSpinBox;
    slots_->setRange(2, 16);
    slots_->setValue(settings_.value("salas/plazas", 4).toInt());
    port_ = new QSpinBox;
    port_->setRange(1024, 65535);
    port_->setValue(settings_.value("salas/puerto", kDefaultPort).toInt());
    host_button_ = new QPushButton(T("Crear sala"));
    hf->addRow(T("Nombre:"), room_name_);
    hf->addRow(T("Contraseña:"), host_password_);
    hf->addRow(T("Jugadores:"), slots_);
    hf->addRow(T("Puerto (UDP):"), port_);
    hf->addRow(host_button_);
    out->addWidget(host_box);

    help_ = new QLabel;
    help_->setWordWrap(true);
    out->addWidget(help_);
    out->addStretch();
    stack_->addWidget(outside);

    // ---- Dentro
    auto* inside = new QWidget;
    auto* in = new QVBoxLayout(inside);
    in->setContentsMargins(0, 0, 0, 0);
    room_ = new QLabel;
    room_->setTextFormat(Qt::PlainText);
    share_ = new QLabel;
    share_->setWordWrap(true);
    share_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    members_ = new QListWidget;
    members_->setFocusPolicy(Qt::NoFocus);
    members_->setMaximumHeight(130);
    chat_ = new QPlainTextEdit;
    chat_->setReadOnly(true);
    chat_->setMaximumBlockCount(500);
    message_ = new QLineEdit;
    message_->setMaxLength(200);
    message_->setPlaceholderText(T("Escribe un mensaje…"));
    auto* send = new QPushButton(T("Enviar"));
    auto* row = new QHBoxLayout;
    row->addWidget(message_);
    row->addWidget(send);
    auto* leave_button = new QPushButton(T("Salir de la sala"));
    in->addWidget(room_);
    in->addWidget(share_);
    in->addWidget(members_);
    in->addWidget(chat_);
    in->addLayout(row);
    in->addWidget(leave_button);
    stack_->addWidget(inside);

    for (QPushButton* b : {join_button_, host_button_, send, leave_button}) b->setAutoDefault(false);
    connect(join_button_, &QPushButton::clicked, this, [this] { start(false); });
    connect(host_button_, &QPushButton::clicked, this, [this] { start(true); });
    connect(address_, &QLineEdit::returnPressed, this, [this] { start(false); });
    connect(join_password_, &QLineEdit::returnPressed, this, [this] { start(false); });
    connect(leave_button, &QPushButton::clicked, this, [this] { if (leave) leave(); });
    auto send_message = [this] {
        const QString text = message_->text().trimmed();
        if (text.isEmpty() || !say) return;
        say(text);
        chat_->appendPlainText(nick_->text() + ": " + text); // la sala no devuelve los mensajes propios
        message_->clear();
    };
    connect(send, &QPushButton::clicked, this, send_message);
    connect(message_, &QLineEdit::returnPressed, this, send_message);
    set_page(Join);
}

void RoomsDialog::set_page(Page page) {
    page_ = page;
    join_box_->setVisible(page == Join);
    host_box_->setVisible(page == Create);
    help_->setText(page == Create
        ? T("Para jugar por internet, abre ese puerto UDP en tu router y da tu IP pública a los demás, o usad todos una "
            "VPN como Tailscale o ZeroTier. Comparte tu dirección solo con gente de confianza.")
        : T("Pide la dirección a quien creó la sala o elige una pública. Tú no tienes que abrir ningún puerto."));
    if (state_ != RoomStatus::Inside) {
        setWindowTitle(page == Create ? T("Crear sala") : T("Conexión directa a una sala"));
        status_->clear();
    }
}

void RoomsDialog::browse() {
    set_page(Join);
    LobbyDialog lobby(settings_, this);
    if (lobby.exec() != QDialog::Accepted || state_ != RoomStatus::Outside) return;
    const PublicRoom room = lobby.chosen();
    address_->setText(room.address);
    join_password_->clear();
    if (room.password) {
        show_error(QString(T("«%1» pide contraseña: escríbela y pulsa Entrar.")).arg(room.name));
        join_password_->setFocus();
    } else if (join_button_->isEnabled()) {
        start(false);
    } else {
        show_error(QString(T("Sala elegida: %1. Abre el juego de 3DS, vuelve aquí y pulsa Entrar.")).arg(room.name));
    }
}

void RoomsDialog::test_start(const QString& target) {
    if (target == "lista") {
        nick_->setText("Invitado");
        QTimer::singleShot(4000, this, [this] {
            for (auto* d : findChildren<LobbyDialog*>()) d->test_choose("salas_publicas.png");
        });
        return browse();
    }
    bool hosting = false;
    const int port = target.toInt(&hosting);
    set_page(hosting ? Create : Join);
    nick_->setText(hosting ? "Creador" : "Invitado");
    if (hosting) port_->setValue(port); else address_->setText(target);
    (hosting ? host_button_ : join_button_)->click();
}

void RoomsDialog::show_error(const QString& text) {
    status_->setText("<b>" + text.toHtmlEscaped() + "</b>");
}

void RoomsDialog::start(bool hosting) {
    if (state_ != RoomStatus::Outside || !join_button_->isEnabled()) return;
    const QString nick = nick_->text().trimmed();
    if (nick.size() < 4) {
        show_error(T("Escribe un apodo de al menos 4 letras."));
        nick_->setFocus();
        return;
    }
    nick_->setText(nick);
    settings_.setValue("salas/apodo", nick);
    chat_->clear();
    if (hosting) {
        const QString name = room_name_->text().trimmed();
        settings_.setValue("salas/nombre", name);
        settings_.setValue("salas/plazas", slots_->value());
        settings_.setValue("salas/puerto", port_->value());
        shared_port_ = port_->value();
        if (!host || !host(nick, name.isEmpty() ? QString(T("Mi sala")) : name, port_->value(), host_password_->text(), slots_->value()))
            return show_error(T("No se pudo crear la sala: ese puerto ya está en uso. Prueba con otro."));
    } else {
        QString address;
        int port = 0;
        if (!parse_address(address_->text(), address, port)) {
            show_error(T("Esa dirección no es válida. Ejemplo: 203.0.113.7 o 203.0.113.7:24872"));
            address_->setFocus();
            return;
        }
        settings_.setValue("salas/direccion", address_->text().trimmed());
        if (!join || !join(nick, address, port, join_password_->text()))
            return show_error(T("No se pudo entrar en la sala."));
    }
    status_->setText(T("Conectando…"));
}

void RoomsDialog::update_status(const RoomStatus& s, bool game_ready) {
    const auto before = state_;
    state_ = s.state;
    const bool can_start = game_ready && s.state == RoomStatus::Outside;
    join_button_->setEnabled(can_start);
    host_button_->setEnabled(can_start);
    stack_->setCurrentIndex(s.state == RoomStatus::Inside ? 1 : 0);
    for (const QString& m : s.messages) chat_->appendPlainText(m);

    if (s.state == RoomStatus::Inside) {
        if (before != RoomStatus::Inside) {
            setWindowTitle(T("Salas de 3DS"));
            status_->setText(T("Estás en la sala. Entra ahora en el modo inalámbrico local del juego."));
        }
        room_->setText(QString("%1  (%2/%3)").arg(s.name).arg(s.members.size()).arg(s.slots_total));
        share_->setVisible(s.hosting);
        if (s.hosting && before != RoomStatus::Inside) {
            QStringList list;
            for (const QString& ip : local_addresses()) list << QString("%1:%2").arg(ip).arg(shared_port_);
            share_->setText(QString(T("En tu misma red: %1\nPor internet: tu IP pública y el puerto UDP %2 abierto en el router."))
                                .arg(list.isEmpty() ? QString("—") : list.join("  ·  ")).arg(shared_port_));
        }
        QStringList lines;
        for (const auto& m : s.members)
            lines << m.nickname + "  —  " + (m.game.isEmpty() ? QString(T("sin juego")) : m.game);
        QStringList shown;
        for (int i = 0; i < members_->count(); ++i) shown << members_->item(i)->text();
        if (lines != shown) {
            members_->clear();
            members_->addItems(lines);
        }
    } else if (!s.error.isEmpty()) {
        show_error(s.error);
    } else if (!game_ready) {
        status_->setText(T("Abre primero el juego de 3DS con el que vas a jugar."));
    } else if (before == RoomStatus::Inside || status_->text().isEmpty() ||
               status_->text() == T("Abre primero el juego de 3DS con el que vas a jugar.")) {
        setWindowTitle(page_ == Create ? T("Crear sala") : T("Conexión directa a una sala"));
        status_->setText(T("Las salas unen el modo inalámbrico local de los juegos, como si las consolas estuvieran juntas. "
                           "No conectan con los servidores de Nintendo."));
    }
}
