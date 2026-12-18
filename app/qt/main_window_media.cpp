// Capturas de pantalla (F12) y grabación de vídeo MP4 (Mayús+F12). Se guardan en la carpeta "capturas".
#include "tr.h"
#include "main_window.h"

#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QFileInfo>
#include <QImage>
#include <QUrl>
#include <QMenu>
#include <cmath>
#include <cstdio>

#include "render_window.h"

namespace {
// Tamaño de salida: el del juego, ampliado a un número entero de veces hasta unos 720 píxeles de alto.
void output_size(Video& video, int& w, int& h) {
    video.game_size(w, h);
    if (w <= 0 || h <= 0) return;
    int scale = std::max(1, int(std::ceil(720.0 / h)));
    w *= scale;
    h *= scale;
    w &= ~1; // el vídeo H.264 necesita medidas pares
    h &= ~1;
}
} // namespace

QString MainWindow::media_path(const QString& suffix) const {
    QDir dir(QDir(base_dir_).filePath("capturas"));
    dir.mkpath(".");
    QString stem = QFileInfo(current_game_).completeBaseName();
    if (stem.isEmpty()) stem = QString("MaxDs");
    QString name = stem + " " + QDateTime::currentDateTime().toString("yyyy-MM-dd HH-mm-ss");
    QString path = dir.filePath(name + suffix);
    for (int n = 2; QFileInfo::exists(path); ++n) path = dir.filePath(QString("%1 (%2)%3").arg(name).arg(n).arg(suffix));
    return path;
}

void MainWindow::take_screenshot() {
    if (!session_.active()) return;
    int w = 0, h = 0;
    output_size(session_.video, w, h);
    std::vector<uint8_t> rgba;
    if (w <= 0 || !render_->render_game_image(w, h, rgba)) {
        show_message(T("No se pudo hacer la captura"));
        return;
    }
    QString path = media_path(".png");
    QImage img(rgba.data(), w, h, w * 4, QImage::Format_RGBA8888);
    bool ok = img.convertToFormat(QImage::Format_RGB32).save(path);
    std::printf("Captura de pantalla %s: %s\n", ok ? "guardada" : "FALLÓ", path.toUtf8().constData());
    show_message(ok ? T("Captura guardada en la carpeta «capturas»") : T("No se pudo guardar la captura"));
}

void MainWindow::toggle_recording() {
    if (session_.recorder.active()) {
        stop_recording();
        return;
    }
    if (!session_.active()) return;
    int w = 0, h = 0;
    output_size(session_.video, w, h);
    if (w <= 0) { show_message(T("Espera a que el juego muestre algo para grabar")); return; }
    recording_path_ = media_path(".mp4");
    std::string error;
    if (!session_.recorder.start(recording_path_.toStdString(), w, h, session_.fps(), session_.sample_rate(), error)) {
        show_message(QString(T("No se pudo grabar: %1")).arg(QString::fromStdString(error)));
        return;
    }
    std::printf("Grabando vídeo %dx%d: %s\n", w, h, recording_path_.toUtf8().constData());
    show_message(T("● Grabando (Mayús+F12 para parar)"));
    sync_media_menu();
}

void MainWindow::stop_recording() {
    if (!session_.recorder.active()) return;
    session_.recorder.stop();
    show_message(T("Vídeo guardado en la carpeta «capturas»"));
    sync_media_menu();
}

void MainWindow::record_frame() {
    Recorder& rec = session_.recorder;
    if (!rec.active()) return;
    std::vector<uint8_t> rgba;
    if (render_->render_game_image(rec.width(), rec.height(), rgba)) rec.push_video(std::move(rgba));
}

void MainWindow::sync_media_menu() {
    bool on = session_.active();
    if (act_screenshot_) act_screenshot_->setEnabled(on);
    if (act_record_) {
        act_record_->setEnabled(on || session_.recorder.active());
        act_record_->setText(session_.recorder.active() ? T("&Parar la grabación") : T("&Grabar vídeo"));
    }
}

void MainWindow::build_media_menu(QMenu* menu) {
    menu->addSeparator();
    act_screenshot_ = menu->addAction(T("Captura de &pantalla"), this, [this] { take_screenshot(); });
    act_screenshot_->setShortcut(QKeySequence("F12"));
    act_record_ = menu->addAction(T("&Grabar vídeo"), this, [this] { toggle_recording(); });
    act_record_->setShortcut(QKeySequence("Shift+F12"));
    menu->addAction(T("Abrir la carpeta de &capturas"), this, [this] {
        QDir dir(QDir(base_dir_).filePath("capturas"));
        dir.mkpath(".");
        QDesktopServices::openUrl(QUrl::fromLocalFile(dir.absolutePath()));
    });
    shortcut_actions_.push_back(act_screenshot_);
    shortcut_actions_.push_back(act_record_);
}
