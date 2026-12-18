// Modo sofá: pantalla completa, biblioteca grande y un menú del juego que se maneja con el mando
// (botón Xbox). El menú también funciona fuera del modo sofá.
#include "tr.h"
#include "main_window.h"

#include <QKeyEvent>
#include <QMenuBar>
#include <QPainter>
#include <QStackedWidget>
#include <QTimer>
#include <functional>

#include "library_page.h"
#include "render_window.h"

namespace {


const char* kLayoutShort[4] = {N("Una encima de otra"), N("Una al lado de otra"), N("Grande + pequeña"), N("Solo una")};
const char* kFilterShort[] = {N("Píxeles nítidos"), N("Suave"), N("Píxeles exactos"), N("Líneas de TV"), N("Rejilla LCD")};

} // namespace


void MainWindow::set_couch_mode(bool on, bool save) {
    couch_ = on;
    if (save) settings_.setValue("sofa/activo", on);
    if (act_couch_) { QSignalBlocker b(act_couch_); act_couch_->setChecked(on); }
    library_page_->set_couch(on);
    if (on && !isFullScreen()) toggle_fullscreen();
    if (!on && isFullScreen()) toggle_fullscreen();
    if (on && stack_->currentWidget() == library_page_) library_page_->focus_list();
}

void MainWindow::open_couch_menu() {
    if (!session_.active() || menu_open_) return;
    menu_open_ = true;
    menu_index_ = 0;
    menu_was_paused_ = paused_;
    if (!paused_) {
        paused_ = true;
        pause_play_time(true);
    }
    session_.input.release_all();
    frame_timer_.start(16);
    refresh_message();
}

void MainWindow::close_couch_menu() {
    if (!menu_open_) return;
    menu_open_ = false;
    session_.video.set_overlay_centered(false);
    if (session_.active() && !menu_was_paused_) {
        paused_ = false;
        pause_play_time(false);
        next_frame_ns_ = clock_.nsecsElapsed();
        frame_timer_.start(0);
    }
    act_pause_->setChecked(paused_);
    refresh_message();
}

std::vector<MainWindow::CouchItem> MainWindow::couch_menu_items() {
    std::vector<CouchItem> items;
    items.push_back({T("Continuar"), [this] { close_couch_menu(); }, nullptr});
    items.push_back({QString(T("Guardar estado  (ranura %1)")).arg(slot_), [this] { close_couch_menu(); save_state(); }, nullptr});
    QString when = QString::fromStdString(session_.state_time(slot_));
    items.push_back({QString(T("Cargar estado  (ranura %1%2)")).arg(slot_).arg(when.isEmpty() ? T(", vacía") : ": " + when),
                     [this] { close_couch_menu(); load_state(); }, nullptr});
    items.push_back({QString(T("Ranura:  ◀  %1  ▶")).arg(slot_), nullptr, [this](int d) { select_slot((slot_ + 10 + d) % 10); }});
    int layout = -1;
    for (int i = 0; i < layout_actions_.size(); ++i)
        if (layout_actions_[i]->isChecked()) layout = i;
    if (layout >= 0 && layout_actions_[layout]->isEnabled()) {
        items.push_back({QString(T("Pantallas:  ◀  %1  ▶")).arg(T(kLayoutShort[layout])), nullptr, [this, layout](int d) {
                             for (int step = 1; step <= 4; ++step) { // saltar las que este juego no tiene
                                 int next = (layout + 4 + d * step) % 4;
                                 if (layout_actions_[next]->isEnabled()) { set_layout(next); sync_view_menu(); return; }
                             }
                         }});
        items.push_back({T("Intercambiar pantallas"), [this] { toggle_swap(); }, nullptr});
    }
    int filter = session_.video.filter();
    items.push_back({QString(T("Filtro:  ◀  %1  ▶")).arg(T(kFilterShort[filter])), nullptr,
                     [this, filter](int d) { set_filter((filter + Video::FilterCount + d) % Video::FilterCount); }});
    items.push_back({T("Captura de pantalla"), [this] { close_couch_menu(); take_screenshot(); }, nullptr});
    items.push_back({session_.recorder.active() ? T("● Parar la grabación") : T("Grabar vídeo"), [this] { close_couch_menu(); toggle_recording(); }, nullptr});
    items.push_back({T("Reiniciar el juego"), [this] { close_couch_menu(); reset_game(); }, nullptr});
    items.push_back({T("Volver a la biblioteca"), [this] { close_couch_menu(); back_to_library(); }, nullptr});
    items.push_back({couch_ ? T("Salir del modo sofá") : T("Modo sofá (pantalla completa)"),
                     [this] { close_couch_menu(); set_couch_mode(!couch_); }, nullptr});
    return items;
}

void MainWindow::couch_menu_input(bool up, bool down, bool left, bool right, bool accept, bool back) {
    auto items = couch_menu_items();
    int n = int(items.size());
    menu_index_ = std::clamp(menu_index_, 0, n - 1);
    if (back) { close_couch_menu(); return; }
    if (up) menu_index_ = (menu_index_ + n - 1) % n;
    if (down) menu_index_ = (menu_index_ + 1) % n;
    const CouchItem& item = items[menu_index_];
    if ((left || right) && item.adjust) item.adjust(right ? 1 : -1);
    if (accept) {
        if (item.activate) { item.activate(); return; }
        if (item.adjust) item.adjust(1);
    }
    if (up || down || left || right || accept) refresh_message();
}

bool MainWindow::couch_menu_key(QKeyEvent* e, bool down) {
    if (!menu_open_) return false;
    if (!down || (e->isAutoRepeat() && e->key() != Qt::Key_Up && e->key() != Qt::Key_Down)) return true;
    switch (e->key()) {
    case Qt::Key_Up: couch_menu_input(true, false, false, false, false, false); break;
    case Qt::Key_Down: couch_menu_input(false, true, false, false, false, false); break;
    case Qt::Key_Left: couch_menu_input(false, false, true, false, false, false); break;
    case Qt::Key_Right: couch_menu_input(false, false, false, true, false, false); break;
    case Qt::Key_Return: case Qt::Key_Enter: case Qt::Key_Space:
        couch_menu_input(false, false, false, false, true, false); break;
    case Qt::Key_Escape: case Qt::Key_Backspace:
        couch_menu_input(false, false, false, false, false, true); break;
    default: break;
    }
    return true;
}

void MainWindow::draw_couch_menu() {
    auto items = couch_menu_items();
    menu_index_ = std::clamp(menu_index_, 0, int(items.size()) - 1);
    qreal dpr = render_->devicePixelRatio();
    // Tamaño según la ventana: que se lea bien desde el sofá.
    int win_h = int(render_->height());
    int row = std::clamp(win_h / 16, 30, 64);
    QFont f = font();
    f.setPixelSize(row * 5 / 9);
    QFont title_font = f;
    title_font.setBold(true);
    title_font.setPixelSize(row * 2 / 3);
    QFontMetrics fm(f);
    int w = 0;
    for (const auto& it : items) w = std::max(w, fm.horizontalAdvance(it.label));
    w = std::max(w, QFontMetrics(title_font).horizontalAdvance(playing_title_)) + row * 2;
    w = std::min(w, int(render_->width()) - 40);
    int h = row * (int(items.size()) + 2) + row / 2;
    QImage img(int(w * dpr), int(h * dpr), QImage::Format_RGB32);
    img.setDevicePixelRatio(dpr);
    img.fill(QColor(24, 26, 34));
    QPainter p(&img);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setFont(title_font);
    p.setPen(QColor(242, 243, 247));
    p.drawText(QRectF(row, 0, w - 2 * row, row * 1.3), Qt::AlignVCenter | Qt::AlignLeft,
               QFontMetrics(title_font).elidedText(playing_title_, Qt::ElideRight, w - 2 * row));
    p.setFont(f);
    for (int i = 0; i < int(items.size()); ++i) {
        QRectF r(row / 2.0, row * 1.4 + i * row, w - row, row - 4);
        if (i == menu_index_) {
            p.setPen(Qt::NoPen);
            p.setBrush(QColor(76, 123, 240));
            p.drawRoundedRect(r, 8, 8);
        }
        p.setPen(i == menu_index_ ? QColor(255, 255, 255) : QColor(205, 209, 222));
        p.drawText(r.adjusted(row / 2.0, 0, 0, 0), Qt::AlignVCenter | Qt::AlignLeft, items[i].label);
    }
    QFont small = f;
    small.setPixelSize(row * 2 / 5);
    p.setFont(small);
    p.setPen(QColor(150, 155, 172));
    p.drawText(QRectF(0, h - row * 0.9, w, row * 0.8), Qt::AlignCenter,
               T("Ⓐ Elegir   Ⓑ Volver al juego   ◀ ▶ Cambiar"));
    p.end();
    session_.video.set_overlay_centered(true);
    session_.video.set_overlay(reinterpret_cast<const uint32_t*>(img.constBits()), img.width(), img.height());
    render_->present();
}
