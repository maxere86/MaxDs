// Portadas automáticas: se descargan de GameTDB (art.gametdb.com) con el código que trae cada juego
// en su cabecera ("CPUS" = Pokémon Platino en español). Se guardan en la carpeta portadas como
// cualquier portada elegida a mano, así que solo se descargan una vez.
#include "main_window.h"

#include <QDate>
#include <algorithm>
#include <cstdio>
#include <functional>
#include <memory>
#include <QDir>
#include <QFileInfo>
#include <QImage>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QSettings>

#include "i18n.h"
#include "library.h"
#include "library_page.h"
#include "tr.h"

namespace {

// "_v2": se descarta la lista antigua, que podía tener juegos de 3DS comprimidos buscados como DS.
const char* kNotFoundKey = "portadas/no_encontradas_v2"; // códigos sin portada en GameTDB ("CPUS@20261218")

// Regiones de GameTDB a probar según la última letra del código del juego.
QStringList regions_for(QChar region) {
    bool es = QString::fromStdString(I18n::current()) == "es";
    switch (region.toUpper().unicode()) {
    case 'E': return {"US"};
    case 'S': return {"ES"};
    case 'F': return {"FR"};
    case 'D': return {"DE"};
    case 'I': return {"IT"};
    case 'H': return {"NL"};
    case 'J': return {"JA"};
    case 'K': return {"KO"};
    case 'U': return {"AU", "EN"};
    case 'P': return es ? QStringList{"ES", "EN", "FR", "DE", "IT"} : QStringList{"EN", "FR", "DE", "ES", "IT"};
    default:  return {"EN", "US"};
    }
}

// Direcciones a probar, de la más parecida al juego a la más genérica.
QStringList cover_urls(const QString& console, const QString& code) {
    QString system = console == "3DS" ? "3ds" : "ds";
    QStringList urls;
    auto add = [&](const QString& region, const QString& c) {
        QString url = QString("https://art.gametdb.com/%1/coverM/%2/%3.jpg").arg(system, region, c);
        if (!urls.contains(url)) urls << url;
    };
    for (const QString& r : regions_for(code[3])) add(r, code);
    add("EN", code);
    add("US", code.left(3) + "E"); // la versión americana del mismo juego
    return urls;
}

} // namespace

bool MainWindow::auto_covers_enabled() const { return settings_.value("portadas/automaticas", true).toBool(); }

void MainWindow::queue_auto_covers(const QList<QString>& games) {
    if (!auto_covers_enabled() || opts_.frames > 0) return; // las pruebas automáticas no descargan nada
    QStringList not_found = settings_.value(kNotFoundKey).toStringList();
    QDate today = QDate::currentDate();
    for (const QString& path : games) {
        if (cover_queue_.contains(path) || settings_.value(game_key(path) + "/sin_portada").toBool()) continue;
        QString code = rom_data(path).code;
        if (code.size() != 4 || !code.at(0).isLetterOrNumber()) continue;
        bool recent_miss = false; // si no estaba, se vuelve a mirar al cabo de 30 días
        for (const QString& entry : not_found)
            if (entry.startsWith(code + "@") &&
                QDate::fromString(entry.mid(5), "yyyyMMdd").daysTo(today) < 30) recent_miss = true;
        if (!recent_miss) cover_queue_ << path;
    }
    if (!cover_busy_) next_auto_cover();
}

void MainWindow::next_auto_cover() {
    if (cover_queue_.isEmpty()) {
        cover_busy_ = false;
        if (covers_downloaded_ > 0) {
            covers_downloaded_ = 0;
            if (!session_.active()) refresh_library();
        }
        return;
    }
    cover_busy_ = true;
    QString path = cover_queue_.takeFirst();
    int core = core_index(path); // también mira dentro de los .zip, .7z y .rar
    QString console = core >= 0 ? QString::fromStdString(cores_[core].console) : "DS";
    QString code = rom_data(path).code;
    if (!net_) net_ = new QNetworkAccessManager(this);

    // Prueba las direcciones una a una; al primer acierto guarda la portada.
    auto urls = std::make_shared<QStringList>(cover_urls(console, code));
    auto attempt = std::make_shared<std::function<void()>>();
    *attempt = [this, path, code, urls, attempt] {
        if (urls->isEmpty()) { // GameTDB no la tiene: no insistir hasta dentro de un mes
            QStringList list = settings_.value(kNotFoundKey).toStringList();
            list.erase(std::remove_if(list.begin(), list.end(), [&](const QString& e) { return e.startsWith(code + "@"); }),
                       list.end());
            list << code + "@" + QDate::currentDate().toString("yyyyMMdd");
            settings_.setValue(kNotFoundKey, list);
            next_auto_cover();
            return;
        }
        QNetworkRequest req{QUrl(urls->takeFirst())};
        req.setRawHeader("User-Agent", "MaxDs");
        req.setTransferTimeout(15000);
        QNetworkReply* reply = net_->get(req);
        connect(reply, &QNetworkReply::finished, this, [this, reply, path, attempt] {
            reply->deleteLater();
            int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            if (reply->error() != QNetworkReply::NoError && status != 404) {
                cover_queue_.clear(); // sin internet o GameTDB caído: ya se intentará al volver a abrir
                cover_busy_ = false;
                return;
            }
            QImage img;
            if (status == 200) img.loadFromData(reply->readAll());
            if (img.isNull()) { (*attempt)(); return; }
            if (img.width() > 720 || img.height() > 720) img = img.scaled(720, 720, Qt::KeepAspectRatio, Qt::SmoothTransformation);
            QDir().mkpath(covers_dir());
            // Si mientras tanto el usuario puso una a mano, se respeta la suya.
            if (cover_path(path).isEmpty() &&
                img.save(covers_dir() + QDir::separator() + QFileInfo(path).completeBaseName() + ".jpg", "JPG", 90)) {
                ++covers_downloaded_;
                settings_.setValue(game_key(path) + "/portada_url", reply->url().toString()); // para Discord
                std::printf("Portada descargada: %s\n", qPrintable(reply->url().toString()));
            }
            next_auto_cover();
        });
    };
    (*attempt)();
}
