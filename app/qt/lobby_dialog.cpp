#include "lobby_dialog.h"

#include <QCheckBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPushButton>
#include <QSettings>
#include <QTreeWidget>
#include <QUrl>
#include <QVBoxLayout>
#include <algorithm>
#include <cstdio>

#include "rooms_dialog.h"
#include "tr.h"

namespace {

// El que citan las guías de la comunidad (no es de larpDs+ ni de Azahar). Se puede cambiar en la ventana.
const QString kDefaultServer = "http://88.198.47.46:5000";
const QString kServerKey = "salas/lista";
constexpr int kNetVersion = 4; // Network::network_version de Azahar: con otra no se puede entrar
constexpr qint64 kMaxAnswer = 4 << 20;

QString plain(const QString& text) { // para buscar: sin mayúsculas ni acentos
    QString out;
    for (QChar c : text.normalized(QString::NormalizationForm_D).toLower())
        if (c.category() != QChar::Mark_NonSpacing) out += c;
    return out;
}

} // namespace

QList<PublicRoom> PublicRoom::parse(const QByteArray& json, bool* ok) {
    const QJsonValue list = QJsonDocument::fromJson(json).object().value("rooms");
    *ok = list.isArray();
    QList<PublicRoom> rooms;
    for (const QJsonValue& v : list.toArray()) {
        const QJsonObject o = v.toObject();
        PublicRoom r;
        r.name = o["name"].toString().simplified().left(100);
        r.description = o["description"].toString().simplified().left(300);
        r.game = o["preferredGameName"].toString().simplified().left(80);
        r.address = QString("%1:%2").arg(o["address"].toString()).arg(o["port"].toInt());
        const QJsonArray players = o["players"].toArray();
        r.players = int(players.size());
        r.max = o["maxPlayers"].toInt();
        r.password = o["hasPassword"].toBool();
        QString host;
        int port = 0;
        if (o["netVersion"].toInt() != kNetVersion || !RoomsDialog::parse_address(r.address, host, port)) continue;
        r.search = r.name + ' ' + r.description + ' ' + r.game;
        for (const QJsonValue& p : players) r.search += ' ' + p.toObject()["gameName"].toString();
        r.search = plain(r.search);
        rooms << r;
    }
    std::stable_sort(rooms.begin(), rooms.end(), [](const PublicRoom& a, const PublicRoom& b) { return a.players > b.players; });
    return rooms;
}

LobbyDialog::LobbyDialog(QSettings& settings, QWidget* parent) : QDialog(parent), settings_(settings) {
    setWindowTitle(T("Salas públicas de 3DS"));
    resize(760, 520);
    auto* root = new QVBoxLayout(this);
    auto* top = new QHBoxLayout;
    search_ = new QLineEdit;
    search_->setPlaceholderText(T("Buscar por juego o nombre (por ejemplo, Mario Kart)"));
    search_->setClearButtonEnabled(true);
    refresh_ = new QPushButton(T("Actualizar"));
    top->addWidget(search_);
    top->addWidget(refresh_);
    root->addLayout(top);
    auto* filters = new QHBoxLayout;
    open_ = new QCheckBox(T("Sin contraseña"));
    people_ = new QCheckBox(T("Con gente dentro"));
    open_->setChecked(settings_.value("salas/lista_abiertas", false).toBool());
    people_->setChecked(settings_.value("salas/lista_gente", false).toBool());
    filters->addWidget(open_);
    filters->addWidget(people_);
    filters->addStretch();
    root->addLayout(filters);
    list_ = new QTreeWidget;
    list_->setHeaderLabels({T("Sala"), T("Juego"), T("Jugadores"), T("Contraseña")});
    list_->setRootIsDecorated(false);
    list_->setUniformRowHeights(true);
    list_->setAlternatingRowColors(true);
    list_->header()->setStretchLastSection(false);
    list_->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    list_->setColumnWidth(1, 220);
    root->addWidget(list_);
    status_ = new QLabel;
    status_->setTextFormat(Qt::PlainText);
    root->addWidget(status_);
    auto* note = new QLabel(T("Esta lista la mantiene gente ajena a larpDs+ y a Azahar. Al entrar en una sala, quien la creó puede ver tu IP: "
                              "no compartas datos personales."));
    note->setWordWrap(true);
    root->addWidget(note);
    auto* bottom = new QHBoxLayout;
    auto* server = new QPushButton(T("Cambiar servidor…"));
    join_ = new QPushButton(T("Entrar"));
    join_->setEnabled(false);
    bottom->addWidget(server);
    bottom->addStretch();
    bottom->addWidget(join_);
    root->addLayout(bottom);
    for (QPushButton* b : {refresh_, server, join_}) b->setAutoDefault(false);

    net_ = new QNetworkAccessManager(this);
    auto choose = [this] {
        auto* item = list_->currentItem();
        if (!item || item->isDisabled()) return;
        chosen_ = rooms_[item->data(0, Qt::UserRole).toInt()];
        accept();
    };
    connect(join_, &QPushButton::clicked, this, choose);
    connect(list_, &QTreeWidget::itemActivated, this, choose);
    connect(list_, &QTreeWidget::currentItemChanged, this, [this](QTreeWidgetItem* i) { join_->setEnabled(i && !i->isDisabled()); });
    connect(search_, &QLineEdit::textChanged, this, &LobbyDialog::show_rooms);
    connect(open_, &QCheckBox::toggled, this, [this](bool on) { settings_.setValue("salas/lista_abiertas", on); show_rooms(); });
    connect(people_, &QCheckBox::toggled, this, [this](bool on) { settings_.setValue("salas/lista_gente", on); show_rooms(); });
    connect(refresh_, &QPushButton::clicked, this, &LobbyDialog::refresh);
    connect(server, &QPushButton::clicked, this, &LobbyDialog::change_server);
    refresh();
}

void LobbyDialog::refresh() {
    if (reply_) return;
    QString server = settings_.value(kServerKey, kDefaultServer).toString();
    while (server.endsWith('/')) server.chop(1);
    QNetworkRequest request(QUrl(server + "/lobby"));
    request.setTransferTimeout(10000);
    request.setHeader(QNetworkRequest::UserAgentHeader, "larpDs");
    refresh_->setEnabled(false);
    status_->setText(T("Buscando salas…"));
    reply_ = net_->get(request);
    connect(reply_, &QNetworkReply::downloadProgress, reply_, [r = reply_](qint64 got, qint64) { if (got > kMaxAnswer) r->abort(); });
    connect(reply_, &QNetworkReply::finished, this, [this, r = reply_] { finished(r); });
}

void LobbyDialog::finished(QNetworkReply* reply) {
    reply->deleteLater();
    reply_ = nullptr;
    refresh_->setEnabled(true);
    bool ok = false;
    QList<PublicRoom> rooms;
    if (reply->error() == QNetworkReply::NoError) rooms = PublicRoom::parse(reply->readAll(), &ok);
    if (!ok) {
        status_->setText(T("No se pudo leer la lista: el servidor no contesta. Prueba más tarde, o entra con la dirección de la sala."));
        return;
    }
    rooms_ = rooms;
    show_rooms();
}

void LobbyDialog::show_rooms() {
    const QString before = list_->currentItem() ? list_->currentItem()->data(0, Qt::UserRole + 1).toString() : QString();
    list_->clear();
    const QStringList words = plain(search_->text()).split(' ', Qt::SkipEmptyParts);
    int people = 0;
    for (int i = 0; i < rooms_.size(); ++i) {
        const PublicRoom& r = rooms_[i];
        if (open_->isChecked() && r.password) continue;
        if (people_->isChecked() && !r.players) continue;
        if (!std::all_of(words.begin(), words.end(), [&](const QString& w) { return r.search.contains(w); })) continue;
        const bool full = r.players >= r.max;
        auto* item = new QTreeWidgetItem(list_, {r.name, r.game, QString("%1/%2").arg(r.players).arg(r.max) + (full ? QString(" ") + T("(llena)") : QString()),
                                                 r.password ? T("Sí") : T("No")});
        item->setData(0, Qt::UserRole, i);
        item->setData(0, Qt::UserRole + 1, r.address);
        item->setToolTip(0, (r.name + (r.description.isEmpty() ? QString() : "\n" + r.description)).toHtmlEscaped().replace('\n', "<br>"));
        item->setDisabled(full);
        if (r.address == before) list_->setCurrentItem(item);
        people += r.players;
    }
    if (!list_->currentItem()) join_->setEnabled(false);
    status_->setText(QString(T("%1 salas, %2 personas dentro")).arg(list_->topLevelItemCount()).arg(people));
}

void LobbyDialog::test_choose(const QString& capture) {
    grab().save(capture);
    std::printf("Salas públicas: %s\n", status_->text().toUtf8().constData());
    // Solo entra si la lista es de pruebas: no hay que molestar a nadie en una sala de verdad.
    if (list_->topLevelItemCount() == 0 || settings_.value(kServerKey, kDefaultServer).toString() == kDefaultServer) return reject();
    list_->setCurrentItem(list_->topLevelItem(0));
    join_->click();
}

void LobbyDialog::change_server() {
    bool ok = false;
    const QString text = QInputDialog::getText(this, T("Servidor de la lista"), T("Dirección del servicio que da la lista (vacía = la de siempre):"),
                                               QLineEdit::Normal, settings_.value(kServerKey, kDefaultServer).toString(), &ok).trimmed();
    if (!ok) return;
    const QUrl url(text, QUrl::StrictMode);
    if (text.isEmpty()) settings_.remove(kServerKey);
    else if (url.isValid() && !url.host().isEmpty() && (url.scheme() == "http" || url.scheme() == "https")) settings_.setValue(kServerKey, text);
    else { QMessageBox::warning(this, T("Servidor de la lista"), T("Esa dirección no es válida. Tiene que empezar por http:// o https://")); return; }
    rooms_.clear();
    show_rooms();
    refresh();
}
