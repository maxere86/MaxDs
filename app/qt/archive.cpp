#include "archive.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QProcess>
#include <QRegularExpression>
#include <QDeadlineTimer>

#include "tr.h"

namespace Archive {

namespace {

QString tar_exe() {
    QString sys = qEnvironmentVariable("SystemRoot", "C:\\Windows");
    return QDir(sys).filePath("System32/tar.exe");
}

struct Cached { qint64 size; QDateTime modified; bool found; Entry entry; };
QHash<QString, Cached>& cache() {
    static QHash<QString, Cached> c;
    return c;
}

} // namespace

bool is_archive(const QString& path) {
    QString s = QFileInfo(path).suffix().toLower();
    return s == "zip" || s == "7z" || s == "rar";
}

QStringList patterns() { return {"*.zip", "*.7z", "*.rar"}; }

bool find_game(const QString& archive, const std::function<bool(const QString&)>& accepts, Entry& out) {
    QFileInfo fi(archive);
    QString key = fi.absoluteFilePath().toLower();
    auto it = cache().find(key);
    if (it != cache().end() && it->size == fi.size() && it->modified == fi.lastModified()) {
        out = it->entry;
        return it->found && accepts(out.name);
    }
    // "tar -tvf" da una línea por archivo: permisos, enlaces, dueño, grupo, tamaño, fecha (3 campos), nombre.
    QProcess p;
    p.start(tar_exe(), {"-tvf", QDir::toNativeSeparators(archive)});
    bool found = false;
    Entry entry;
    if (p.waitForFinished(20000) && p.exitCode() == 0) {
        static const QRegularExpression line(R"(^\S+\s+\d+\s+\S+\s+\S+\s+(\d+)\s+\S+\s+\S+\s+\S+\s(.+)$)");
        for (const QString& l : QString::fromUtf8(p.readAllStandardOutput()).split('\n')) {
            QRegularExpressionMatch m = line.match(l.trimmed());
            if (!m.hasMatch() || m.captured(2).endsWith('/') || !accepts(m.captured(2))) continue;
            entry = {m.captured(2), m.captured(1).toLongLong()};
            found = true;
            break;
        }
    } else {
        p.kill();
    }
    cache().insert(key, {fi.size(), fi.lastModified(), found, entry});
    out = entry;
    return found;
}

QByteArray read_head(const QString& archive, const QString& inner, qint64 max) {
    QProcess p;
    p.start(tar_exe(), {"-xOf", QDir::toNativeSeparators(archive), inner});
    QByteArray data;
    QDeadlineTimer deadline(15000);
    while (data.size() < max && !deadline.hasExpired()) {
        if (!p.waitForReadyRead(int(qMax<qint64>(1, deadline.remainingTime())))) {
            data += p.readAllStandardOutput();
            break; // terminó (o no hay más)
        }
        data += p.readAllStandardOutput();
    }
    p.kill();
    p.waitForFinished(2000);
    return data.left(max);
}

bool extract(const QString& archive, const Entry& inner, const QString& dest,
             const std::function<bool(qint64, qint64)>& progress, QString& error) {
    QDir().mkpath(QFileInfo(dest).absolutePath());
    QString partial = dest + ".parcial";
    QFile::remove(partial);
    QProcess p;
    p.setStandardOutputFile(partial);
    p.start(tar_exe(), {"-xOf", QDir::toNativeSeparators(archive), inner.name});
    if (!p.waitForStarted(5000)) {
        error = T("no se pudo ejecutar tar.exe de Windows");
        return false;
    }
    bool cancelled = false;
    while (!p.waitForFinished(100)) {
        QCoreApplication::processEvents();
        if (progress && !progress(QFileInfo(partial).size(), inner.size)) {
            cancelled = true;
            p.kill();
            p.waitForFinished(3000);
            break;
        }
    }
    qint64 got = QFileInfo(partial).size();
    if (cancelled || p.exitStatus() != QProcess::NormalExit || p.exitCode() != 0 || got == 0 ||
        (inner.size > 0 && got != inner.size)) {
        QFile::remove(partial);
        if (!cancelled) error = QString(T("no se pudo descomprimir %1 (tar %2)")).arg(inner.name).arg(p.exitCode());
        return false;
    }
    QFile::remove(dest);
    if (!QFile::rename(partial, dest)) {
        QFile::remove(partial);
        error = T("no se pudo guardar el juego descomprimido en ") + QDir::toNativeSeparators(dest);
        return false;
    }
    return true;
}

} // namespace Archive
