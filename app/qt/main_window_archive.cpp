// Juegos comprimidos: se descomprimen en cache\juegos al abrirlos. Se guardan los dos últimos
// para no tener que esperar otra vez al volver a jugar; los demás se borran solos.
#include "main_window.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QProgressDialog>

#include "archive.h"
#include "rom_info.h"
#include "tr.h"

namespace {

constexpr int kKeepGames = 2;
constexpr qint64 kHeadBytes = 8 * 1024 * 1024; // suficiente para el nombre e icono de casi todos los juegos

QString origin_text(const QFileInfo& archive) {
    return archive.absoluteFilePath() + "|" + QString::number(archive.size()) + "|" +
           archive.lastModified().toString(Qt::ISODate);
}

} // namespace

int MainWindow::core_index(const QString& path) {
    if (!Archive::is_archive(path)) return core_for_file(cores_, QDir::toNativeSeparators(path).toStdString());
    Archive::Entry entry;
    auto accepts = [this](const QString& name) { return core_for_file(cores_, name.toStdString()) >= 0; };
    if (!Archive::find_game(path, accepts, entry)) return -1;
    return core_for_file(cores_, entry.name.toStdString());
}

void MainWindow::read_archive_info(const QString& archive, RomInfo& info) {
    Archive::Entry entry;
    auto accepts = [this](const QString& name) { return core_for_file(cores_, name.toStdString()) >= 0; };
    if (!Archive::find_game(archive, accepts, entry)) return;
    QByteArray head = Archive::read_head(archive, entry.name, kHeadBytes);
    std::vector<uint8_t> bytes(head.begin(), head.end());
    read_rom_info_bytes(bytes, QFileInfo(entry.name).suffix().toStdString(), info);
}

QString MainWindow::prepare_archive(const QString& archive, QString& error) {
    Archive::Entry entry;
    auto accepts = [this](const QString& name) { return core_for_file(cores_, name.toStdString()) >= 0; };
    if (!Archive::find_game(archive, accepts, entry)) {
        error = T("dentro no hay ningún juego de DS ni de 3DS");
        return {};
    }
    QFileInfo fi(archive);
    QDir dir(base_dir_ + "cache/juegos");
    dir.mkpath(".");
    // Mismo nombre que el comprimido: las partidas y los trucos se llaman igual que sin comprimir.
    QString dest = dir.filePath(fi.completeBaseName() + "." + QFileInfo(entry.name).suffix().toLower());
    QString origin_file = dest + ".origen";
    QString origin = origin_text(fi);

    QFile of(origin_file);
    bool ready = QFileInfo::exists(dest) && of.open(QIODevice::ReadOnly) && QString::fromUtf8(of.readAll()) == origin;
    of.close();
    if (!ready) {
        QProgressDialog progress(QString(T("Descomprimiendo %1…")).arg(fi.fileName()), T("Cancelar"), 0, 1000, this);
        progress.setWindowTitle(T("Abrir juego"));
        progress.setWindowModality(Qt::WindowModal);
        progress.setMinimumDuration(400);
        bool ok = Archive::extract(archive, entry, dest, [&](qint64 done, qint64 total) {
            if (total > 0) progress.setValue(int(qMin<qint64>(999, done * 1000 / total)));
            return !progress.wasCanceled();
        }, error);
        progress.close();
        if (!ok) return {}; // cancelado: error vacío, no se avisa
        if (of.open(QIODevice::WriteOnly | QIODevice::Truncate)) { of.write(origin.toUtf8()); of.close(); }
    }
    QFile(dest).setFileTime(QDateTime::currentDateTime(), QFileDevice::FileModificationTime);

    // Se borran los juegos descomprimidos más antiguos (los .origen van con ellos).
    QFileInfoList games;
    for (const QFileInfo& f : dir.entryInfoList(QDir::Files, QDir::Time))
        if (!f.fileName().endsWith(".origen") && !f.fileName().endsWith(".parcial")) games << f;
    for (int i = kKeepGames; i < games.size(); ++i) {
        QFile::remove(games[i].absoluteFilePath());
        QFile::remove(games[i].absoluteFilePath() + ".origen");
    }
    return QDir::toNativeSeparators(dest);
}
