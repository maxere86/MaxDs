// Actualizaciones automáticas desde las versiones publicadas en GitHub (Releases).
//
// 1. Al abrir (si está activado) o con Ayuda -> Buscar actualizaciones, se pide a la API de
//    GitHub la última versión publicada. No se manda ningún dato del usuario.
// 2. Si es más nueva que la que corre, se ofrece instalarla (con la lista de cambios).
// 3. Se descarga el ZIP, se descomprime con tar.exe (viene con Windows 10/11) y se cambian SOLO
//    los archivos del programa. Lo que se reemplaza se guarda en "version_anterior".
//    Partidas, estados, capturas, copias, portadas, trucos y MaxDs.ini no se tocan nunca.
// 4. larpDs+ se vuelve a abrir solo con la versión nueva.
#include "tr.h"
#include "main_window.h"
#include "maxds_version.h"

#include <QActionGroup>
#include <QApplication>
#include <QCheckBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QMenu>
#include <QMessageBox>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QProcess>
#include <QProgressDialog>
#include <QPushButton>
#include <QTextBrowser>
#include <QTimer>
#include <QVBoxLayout>
#include <cstdio>

namespace {

// Carpetas y archivos del usuario que una actualización nunca toca.
bool is_user_data(const QString& rel) {
    static const QStringList folders = {"saves", "states", "portadas", "trucos", "system", "respaldos",
                                        "capturas", "texturas", "version_anterior", "actualizacion", "cache"};
    QString first = rel.section('/', 0, 0).toLower();
    if (rel.contains('/') && folders.contains(first)) return true;
    QString lower = rel.toLower();
    return lower == "maxds.ini" || lower == "emulador.ini";
}

// "v1.2.3" -> {1,2,3}; compara por números.
int compare_versions(QString a, QString b) {
    if (a.startsWith('v') || a.startsWith('V')) a.remove(0, 1);
    if (b.startsWith('v') || b.startsWith('V')) b.remove(0, 1);
    QStringList pa = a.split('.'), pb = b.split('.');
    for (int i = 0; i < std::max(pa.size(), pb.size()); ++i) {
        int x = i < pa.size() ? pa[i].toInt() : 0;
        int y = i < pb.size() ? pb[i].toInt() : 0;
        if (x != y) return x < y ? -1 : 1;
    }
    return 0;
}

void log(const QString& s) { std::printf("Actualización: %s\n", s.toUtf8().constData()); std::fflush(stdout); }

} // namespace

// Config -> Idioma: los idiomas de la carpeta "idiomas". Se aplica al volver a abrir larpDs+.
void MainWindow::build_language_menu(QMenu* config) {
    QMenu* menu = config->addMenu(T("&Idioma / Language"));
    auto* group = new QActionGroup(menu);
    QString folder = QDir(QCoreApplication::applicationDirPath()).filePath("idiomas");
    for (const I18n::Language& lang : I18n::available(folder.toStdString())) {
        QString code = QString::fromStdString(lang.code);
        QAction* a = menu->addAction(QString::fromStdString(lang.name));
        a->setCheckable(true);
        a->setChecked(code.toStdString() == I18n::current());
        group->addAction(a);
        connect(a, &QAction::triggered, this, [this, code] {
            if (code.toStdString() == I18n::current()) return;
            settings_.setValue("idioma", code);
            settings_.sync();
            auto answer = QMessageBox::question(this, T("Idioma / Language"),
                T("El idioma cambiará al volver a abrir larpDs+.\nThe language will change when larpDs+ restarts.\n\n¿Reiniciar ahora? / Restart now?"));
            if (answer != QMessageBox::Yes) return;
            if (session_.active()) back_to_library(); // guarda la partida
            QProcess::startDetached(QCoreApplication::applicationFilePath(), {}, QCoreApplication::applicationDirPath());
            close();
        });
    }
}

QString MainWindow::running_version() const {
    return opts_.fake_version.isEmpty() ? QString(MAXDS_VERSION) : opts_.fake_version;
}

void MainWindow::build_update_menu(QMenu* help) {
    help->addAction(T("&Buscar actualizaciones…"), this, [this] { check_for_updates(true); });
    QAction* automatic = help->addAction(T("Buscar actualizaciones al &abrir"));
    automatic->setCheckable(true);
    automatic->setChecked(settings_.value("actualizaciones/al_abrir", true).toBool());
    connect(automatic, &QAction::toggled, this, [this](bool on) { settings_.setValue("actualizaciones/al_abrir", on); });
    help->addSeparator();
}

// Al arrancar: limpia la descarga anterior, avisa si se acaba de actualizar y busca otra versión.
void MainWindow::startup_update_check() {
    QDir(QDir(base_dir_).filePath("actualizacion")).removeRecursively();
    QString installed = settings_.value("actualizaciones/instalada").toString();
    if (!installed.isEmpty()) {
        settings_.remove("actualizaciones/instalada");
        if (compare_versions(installed, MAXDS_VERSION) == 0 && opts_.frames <= 0)
            QTimer::singleShot(500, this, [this] {
                QMessageBox::information(this, T("larpDs+ actualizado"),
                    QString(T("Ya tienes larpDs+ %1.\n\nTus partidas y ajustes siguen igual. La versión anterior "
                            "quedó guardada en la carpeta «version_anterior» por si la necesitas.")).arg(MAXDS_VERSION));
            });
    }
    if (opts_.test_update) { QTimer::singleShot(200, this, [this] { check_for_updates(true); }); return; }
    if (opts_.frames > 0) return; // pruebas: nunca
    if (settings_.value("actualizaciones/al_abrir", true).toBool())
        QTimer::singleShot(3000, this, [this] { check_for_updates(false); });
}

void MainWindow::check_for_updates(bool manual) {
    if (!net_) net_ = new QNetworkAccessManager(this);
    QNetworkRequest req(QUrl("https://api.github.com/repos/" MAXDS_REPO "/releases/latest"));
    req.setRawHeader("Accept", "application/vnd.github+json");
    req.setRawHeader("User-Agent", "MaxDs-actualizador");
    req.setTransferTimeout(15000);
    QNetworkReply* reply = net_->get(req);
    connect(reply, &QNetworkReply::finished, this, [this, reply, manual] {
        reply->deleteLater();
        auto fail = [&](const QString& why) {
            log("no se pudo comprobar: " + why);
            if (manual && !opts_.test_update)
                QMessageBox::warning(this, T("Buscar actualizaciones"),
                                     T("No se pudo comprobar si hay una versión nueva.\n\n") + why);
            if (opts_.test_update) close();
        };
        if (reply->error() != QNetworkReply::NoError) { fail(reply->errorString()); return; }
        QJsonObject rel = QJsonDocument::fromJson(reply->readAll()).object();
        QString tag = rel.value("tag_name").toString();
        if (tag.isEmpty()) { fail(T("respuesta inesperada de GitHub")); return; }

        QString url;
        qint64 size = 0;
        for (const QJsonValue& v : rel.value("assets").toArray()) {
            QJsonObject a = v.toObject();
            QString name = a.value("name").toString();
            if (!name.endsWith(".zip", Qt::CaseInsensitive)) continue;
            bool windows = name.contains("windows", Qt::CaseInsensitive);
            if (url.isEmpty() || windows) {
                url = a.value("browser_download_url").toString();
                size = qint64(a.value("size").toDouble());
            }
        }
        log(QString("última publicada %1, esta es %2").arg(tag, running_version()));
        if (compare_versions(tag, running_version()) <= 0) {
            if (manual && !opts_.test_update)
                QMessageBox::information(this, T("Buscar actualizaciones"),
                                         QString(T("Tienes la última versión (%1).")).arg(running_version()));
            if (opts_.test_update) close();
            return;
        }
        if (!manual && settings_.value("actualizaciones/omitir").toString() == tag) return;
        if (url.isEmpty()) { fail(T("la versión ") + tag + T(" no tiene un ZIP para descargar")); return; }
        offer_update(tag, rel.value("name").toString(), rel.value("body").toString(), url, size);
    });
}

void MainWindow::offer_update(const QString& tag, const QString& title, const QString& notes,
                              const QString& url, qint64 size) {
    if (opts_.test_update) { download_update(tag, url, size); return; } // pruebas: aceptar solo

    QDialog dialog(this);
    dialog.setWindowTitle(T("Hay una versión nueva de larpDs+"));
    dialog.resize(560, 460);
    auto* layout = new QVBoxLayout(&dialog);
    auto* head = new QLabel(QString(T("<b>%1</b> ya está disponible. Tú tienes la %2.<br>"
                                    "Tus partidas y ajustes no se tocan al actualizar."))
                                .arg((title.isEmpty() ? tag : title).toHtmlEscaped(), running_version()));
    head->setWordWrap(true);
    layout->addWidget(head);
    auto* text = new QTextBrowser;
    text->setOpenExternalLinks(true);
    text->setMarkdown(notes.isEmpty() ? QString(T("(Sin notas.)")) : notes);
    layout->addWidget(text, 1);
    auto* buttons = new QDialogButtonBox;
    QPushButton* now = buttons->addButton(QString(T("Actualizar ahora (%1 MB)")).arg(size / 1048576.0, 0, 'f', 1),
                                          QDialogButtonBox::AcceptRole);
    QPushButton* later = buttons->addButton(T("Ahora no"), QDialogButtonBox::RejectRole);
    QPushButton* skip = buttons->addButton(T("Omitir esta versión"), QDialogButtonBox::DestructiveRole);
    layout->addWidget(buttons);
    QAbstractButton* chosen = nullptr;
    connect(buttons, &QDialogButtonBox::clicked, &dialog, [&](QAbstractButton* b) { chosen = b; dialog.accept(); });
    now->setDefault(true);
    dialog.exec();
    if (chosen == skip) { settings_.setValue("actualizaciones/omitir", tag); return; }
    if (chosen != now) { (void)later; return; }

    // La carpeta tiene que poder escribirse (no vale, por ejemplo, Archivos de programa).
    QFile probe(QDir(base_dir_).filePath(".prueba_escritura"));
    if (!probe.open(QIODevice::WriteOnly)) {
        QMessageBox::warning(this, T("Actualizar"),
                             T("larpDs+ no puede escribir en su carpeta:\n") + QDir::toNativeSeparators(base_dir_) +
                                 T("\n\nMuévela a otro sitio (por ejemplo, el Escritorio) o descarga la versión "
                                 "nueva a mano desde GitHub."));
        return;
    }
    probe.close();
    probe.remove();
    download_update(tag, url, size);
}

void MainWindow::download_update(const QString& tag, const QString& url, qint64 size) {
    QDir work(QDir(base_dir_).filePath("actualizacion"));
    work.removeRecursively();
    work.mkpath(".");
    QString zip_path = work.filePath("MaxDs.zip");
    auto* file = new QFile(zip_path, this);
    if (!file->open(QIODevice::WriteOnly)) { log("no se pudo crear " + zip_path); delete file; return; }

    QNetworkRequest req{QUrl(url)};
    req.setRawHeader("User-Agent", "MaxDs-actualizador");
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    QNetworkReply* reply = net_->get(req);
    log("descargando " + url);

    QProgressDialog* progress = nullptr;
    if (!opts_.test_update) {
        progress = new QProgressDialog(T("Descargando larpDs+ %1…").arg(tag), T("Cancelar"), 0, 1000, this);
        progress->setWindowTitle(T("Actualizar larpDs+"));
        progress->setWindowModality(Qt::WindowModal);
        progress->setMinimumDuration(0);
        progress->setValue(0);
        connect(progress, &QProgressDialog::canceled, reply, &QNetworkReply::abort);
    }
    connect(reply, &QNetworkReply::readyRead, this, [reply, file] { file->write(reply->readAll()); });
    connect(reply, &QNetworkReply::downloadProgress, this, [progress, size](qint64 got, qint64 total) {
        if (total <= 0) total = size;
        if (progress && total > 0) progress->setValue(int(got * 1000 / total));
    });
    connect(reply, &QNetworkReply::finished, this, [this, reply, file, progress, tag, zip_path] {
        file->write(reply->readAll());
        file->close();
        file->deleteLater();
        reply->deleteLater();
        if (progress) progress->deleteLater();
        if (reply->error() != QNetworkReply::NoError) {
            log("descarga fallida: " + reply->errorString());
            if (reply->error() != QNetworkReply::OperationCanceledError && !opts_.test_update)
                QMessageBox::warning(this, T("Actualizar"), T("No se pudo descargar la actualización.\n\n") + reply->errorString());
            QDir(QDir(base_dir_).filePath("actualizacion")).removeRecursively();
            if (opts_.test_update) close();
            return;
        }
        log(QString("descargado (%1 MB)").arg(QFileInfo(zip_path).size() / 1048576.0, 0, 'f', 1));
        install_update(tag, zip_path);
    });
}

void MainWindow::install_update(const QString& tag, const QString& zip_path) {
    auto fail = [&](const QString& why) {
        log("no se pudo instalar: " + why);
        if (!opts_.test_update)
            QMessageBox::warning(this, T("Actualizar"), T("No se pudo instalar la actualización.\n\n") + why +
                                                         T("\n\nlarpDs+ sigue en la versión ") + running_version() + ".");
        if (opts_.test_update) close();
    };

    // 1. Descomprimir con el tar.exe de Windows.
    QDir work(QFileInfo(zip_path).absolutePath());
    QString unpacked = work.filePath("nuevo");
    QDir().mkpath(unpacked);
    QString tar = QDir(qEnvironmentVariable("SystemRoot", "C:/Windows")).filePath("System32/tar.exe");
    int code = QProcess::execute(tar, {"-xf", QDir::toNativeSeparators(zip_path), "-C", QDir::toNativeSeparators(unpacked)});
    if (code != 0) { fail(QString(T("no se pudo descomprimir el ZIP (tar %1)")).arg(code)); return; }

    // 2. Encontrar la carpeta que trae el programa (el ZIP la puede tener dentro de otra).
    //    MaxDs.exe es el nombre antiguo.
    QString root, program;
    for (const char* name : {"larpDs.exe", "MaxDs.exe"}) {
        QDirIterator find(unpacked, {name}, QDir::Files, QDirIterator::Subdirectories);
        if (!find.hasNext()) continue;
        root = QFileInfo(find.next()).absolutePath();
        program = name;
        break;
    }
    if (root.isEmpty()) { fail(T("el ZIP no trae larpDs.exe")); return; }

    // 3. Cerrar el juego (guarda la partida) antes de tocar nada.
    if (session_.active()) back_to_library();

    // 4. Cambiar los archivos del programa. Lo que se reemplaza se mueve a version_anterior
    //    (Windows deja mover un .exe o .dll en uso, pero no sobrescribirlo).
    QDir base(base_dir_);
    QDir backup(base.filePath("version_anterior"));
    backup.removeRecursively();
    QStringList moved, added;
    bool ok = true;
    QString error;
    QDirIterator it(root, QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        QString src = it.next();
        QString rel = QDir(root).relativeFilePath(src);
        if (is_user_data(rel)) continue;
        QString dst = base.filePath(rel);
        // La copia con el nombre antiguo solo hace falta donde ya se usaba.
        if (program == "larpDs.exe" && rel.compare("MaxDs.exe", Qt::CaseInsensitive) == 0 && !QFileInfo::exists(dst)) continue;
        QDir().mkpath(QFileInfo(dst).absolutePath());
        if (QFileInfo::exists(dst)) {
            QString keep = backup.filePath(rel);
            QDir().mkpath(QFileInfo(keep).absolutePath());
            if (!QFile::rename(dst, keep)) { ok = false; error = T("no se pudo apartar ") + rel; break; }
            moved << rel;
        }
        if (!QFile::copy(src, dst)) { ok = false; error = T("no se pudo copiar ") + rel; break; }
        added << rel;
    }
    if (!ok) { // deshacer: quitar lo nuevo y devolver lo de antes
        for (const QString& rel : added) QFile::remove(base.filePath(rel));
        for (const QString& rel : moved) QFile::rename(backup.filePath(rel), base.filePath(rel));
        fail(error);
        return;
    }
    log(QString("instalada %1 (%2 archivos)").arg(tag).arg(added.size()));
    settings_.setValue("actualizaciones/instalada", tag.startsWith('v') ? tag.mid(1) : tag);
    settings_.sync();

    // 5. Abrir la versión nueva y cerrar esta.
    if (opts_.test_update) { close(); return; } // pruebas: sin volver a abrir
    QProcess::startDetached(base.filePath(program), {}, base_dir_);
    close();
}
