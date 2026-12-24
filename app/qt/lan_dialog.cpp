#include "lan_dialog.h"

#include <QDateTime>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHostAddress>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QNetworkInterface>
#include <QPushButton>
#include <QRegularExpression>
#include <QUdpSocket>
#include <QVBoxLayout>
#include <QtEndian>

#include <cstdio>

#include "rooms_dialog.h"
#include "tr.h"

namespace {

// Los mismos paquetes que lan_mp.cpp: marca, sesión, tipo y remitente; la respuesta añade jugadores, máximo, nombre y juego.
constexpr quint32 kMagic = 0x3250444C;
constexpr quint16 kPort = 7073;
constexpr char kQuery = 1, kOffer = 2;
constexpr int kHead = 10, kOfferSize = kHead + 2 + 32 + 64;

QString text_at(const QByteArray& b, int at, int size) {
    const QByteArray part = b.mid(at, size);
    return QString::fromUtf8(part.constData(), int(qstrnlen(part.constData(), uint(part.size())))).simplified();
}

} // namespace

LanDialog::LanDialog(const QString& last_address, QWidget* parent) : QDialog(parent) {
    setWindowTitle(T("Jugar con un móvil u otro PC (DS)"));
    setMinimumWidth(460);
    auto* root = new QVBoxLayout(this);
    auto* help = new QLabel(T("Los dos aparatos tienen que estar en la misma red Wi-Fi. Uno crea la partida y los demás se unen. "
                              "En el móvil está en: dejar pulsado el juego → «Jugar con móviles o PC cercanos».\n\n"
                              "El juego se encenderá de nuevo: guarda antes dentro del juego."));
    help->setWordWrap(true);
    root->addWidget(help);

    auto* join_box = new QGroupBox(T("Unirse a una partida"));
    auto* jl = new QVBoxLayout(join_box);
    list_ = new QListWidget;
    list_->setMaximumHeight(110);
    searching_ = new QLabel(T("Buscando partidas…"));
    join_ = new QPushButton(T("Unirse a la elegida"));
    join_->setEnabled(false);
    edit_ = new QLineEdit(last_address);
    edit_->setPlaceholderText("192.168.1.20");
    auto* typed = new QPushButton(T("Unirse"));
    auto* row = new QHBoxLayout;
    row->addWidget(new QLabel(T("O escribe su dirección:")));
    row->addWidget(edit_);
    row->addWidget(typed);
    error_ = new QLabel;
    error_->hide();
    jl->addWidget(searching_);
    jl->addWidget(list_);
    jl->addWidget(join_);
    jl->addLayout(row);
    jl->addWidget(error_);
    root->addWidget(join_box);

    auto* host_box = new QGroupBox(T("Crear una partida"));
    auto* hl = new QVBoxLayout(host_box);
    const QStringList mine = RoomsDialog::local_addresses();
    auto* where = new QLabel(QString(T("Los demás la verán en su lista. Si no, que escriban la dirección de este PC: %1\n"
                                       "Si Windows pregunta por el firewall, permite el acceso.")).arg(mine.isEmpty() ? QString("—") : mine.join("  ·  ")));
    where->setWordWrap(true);
    where->setTextInteractionFlags(Qt::TextSelectableByMouse);
    auto* create = new QPushButton(T("Crear partida"));
    hl->addWidget(where);
    hl->addWidget(create);
    root->addWidget(host_box);

    for (QPushButton* b : {join_, typed, create}) b->setAutoDefault(false);
    auto join_selected = [this] {
        if (auto* item = list_->currentItem(); item && join_->isEnabled()) { address_ = item->data(Qt::UserRole).toString(); accept(); }
    };
    connect(join_, &QPushButton::clicked, this, join_selected);
    connect(list_, &QListWidget::itemDoubleClicked, this, join_selected);
    connect(list_, &QListWidget::currentItemChanged, this, [this](QListWidgetItem* i) { join_->setEnabled(i && i->flags().testFlag(Qt::ItemIsEnabled)); });
    connect(typed, &QPushButton::clicked, this, &LanDialog::join_typed);
    connect(edit_, &QLineEdit::returnPressed, this, &LanDialog::join_typed);
    connect(create, &QPushButton::clicked, this, [this] { address_.clear(); accept(); });

    socket_ = new QUdpSocket(this);
    socket_->bind(QHostAddress(QHostAddress::AnyIPv4), 0);
    connect(socket_, &QUdpSocket::readyRead, this, &LanDialog::read_answers);
    connect(&timer_, &QTimer::timeout, this, &LanDialog::search);
    timer_.start(1000);
    search();
}

void LanDialog::search() {
    QByteArray query(kHead, '\0');
    qToLittleEndian(kMagic, query.data());
    query[8] = kQuery;
    socket_->writeDatagram(query, QHostAddress(QHostAddress::Broadcast), kPort);
    for (const QNetworkInterface& card : QNetworkInterface::allInterfaces()) { // la de cada red: Windows solo usa una con la general
        if (!card.flags().testFlag(QNetworkInterface::IsRunning) || card.flags().testFlag(QNetworkInterface::IsLoopBack)) continue;
        for (const QNetworkAddressEntry& e : card.addressEntries())
            if (!e.broadcast().isNull()) socket_->writeDatagram(query, e.broadcast(), kPort);
    }
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    games_.removeIf([now](auto it) { return now - it->heard > 4000; });
    refresh();
}

void LanDialog::read_answers() {
    while (socket_->hasPendingDatagrams()) {
        QByteArray b(int(qMax<qint64>(0, socket_->pendingDatagramSize())), '\0');
        QHostAddress from;
        quint16 port = 0;
        if (socket_->readDatagram(b.data(), b.size(), &from, &port) < kOfferSize) continue;
        if (qFromLittleEndian<quint32>(b.constData()) != kMagic || b[8] != kOffer) continue;
        const QString address = QString("%1:%2").arg(QHostAddress(from.toIPv4Address()).toString()).arg(port);
        const quint32 session = qFromLittleEndian<quint32>(b.constData() + 4);
        bool repeated = false; // la misma partida puede contestar desde dos redes
        for (auto i = games_.cbegin(); i != games_.cend(); ++i) repeated |= i->session == session && i.key() != address;
        if (repeated || (games_.size() >= 32 && !games_.contains(address))) continue;
        const int players = quint8(b[kHead]), max = quint8(b[kHead + 1]);
        games_[address] = {QString("%1  —  %2  (%3/%4)").arg(text_at(b, kHead + 2, 32), text_at(b, kHead + 34, 64)).arg(players).arg(max),
                           session, QDateTime::currentMSecsSinceEpoch(), players >= max};
    }
    refresh();
}

void LanDialog::refresh() {
    QStringList shown, now;
    for (int i = 0; i < list_->count(); ++i) shown << list_->item(i)->data(Qt::UserRole).toString() + list_->item(i)->text();
    for (auto i = games_.cbegin(); i != games_.cend(); ++i) now << i.key() + i->text;
    searching_->setVisible(games_.isEmpty());
    if (shown == now) return;
    const QString chosen = list_->currentItem() ? list_->currentItem()->data(Qt::UserRole).toString() : QString();
    list_->clear();
    for (auto i = games_.cbegin(); i != games_.cend(); ++i) {
        auto* item = new QListWidgetItem(i->text, list_);
        item->setData(Qt::UserRole, i.key());
        if (i->full) item->setFlags(Qt::NoItemFlags);
        else if (i.key() == chosen || chosen.isEmpty()) list_->setCurrentItem(item);
    }
}

void LanDialog::test_join_first() {
    std::printf("Partidas encontradas: %d\n", int(games_.size()));
    if (join_->isEnabled()) join_->click();
    else reject();
}

void LanDialog::join_typed() {
    static const QRegularExpression pattern("^(\\d{1,3}\\.\\d{1,3}\\.\\d{1,3}\\.\\d{1,3})(:\\d{1,5})?$");
    const auto m = pattern.match(edit_->text().trimmed());
    if (!m.hasMatch() || QHostAddress(m.captured(1)).isNull()) {
        error_->setText(T("Esa dirección no es válida. Ejemplo: 192.168.1.20"));
        error_->show();
        return;
    }
    address_ = m.captured(0);
    accept();
}
