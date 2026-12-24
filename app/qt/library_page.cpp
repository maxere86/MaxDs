#include "tr.h"
#include "library_page.h"
#include "library.h"

#include <QApplication>
#include <QButtonGroup>
#include <QComboBox>
#include <QDir>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListView>
#include <QMenu>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QScrollBar>
#include <QSettings>
#include <QShortcut>
#include <QSortFilterProxyModel>
#include <QStackedLayout>
#include <QStandardItemModel>
#include <QStyledItemDelegate>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>

namespace {

enum Role {
    PathRole = Qt::UserRole + 1, ConsoleRole, TitleRole, SubtitleRole, PublisherRole, VersionRole,
    IconRole, CoverRole, SecondsRole, LastRole, SearchRole, TintRole, FavoriteRole,
};

const int kCardSizes[3] = {130, 170, 220};

// Color de fondo para un juego sin portada: el tono medio de su icono, oscurecido.
QColor icon_tint(const QImage& icon) {
    if (icon.isNull()) return QColor(60, 64, 82);
    QImage img = icon.convertToFormat(QImage::Format_ARGB32);
    double r = 0, g = 0, b = 0, n = 0;
    for (int y = 0; y < img.height(); ++y) {
        const QRgb* row = reinterpret_cast<const QRgb*>(img.constScanLine(y));
        for (int x = 0; x < img.width(); ++x) {
            if (qAlpha(row[x]) < 128) continue;
            QColor c(row[x]);
            double w = 0.3 + c.hsvSaturationF(); // dar más peso a los colores vivos
            r += c.red() * w; g += c.green() * w; b += c.blue() * w; n += w;
        }
    }
    if (n == 0) return QColor(60, 64, 82);
    QColor avg(int(r / n), int(g / n), int(b / n));
    return QColor::fromHsv(avg.hsvHue() < 0 ? 230 : avg.hsvHue(), std::min(avg.hsvSaturation(), 170), 120);
}

// Dibuja la portada o, si no hay, el icono del juego sobre un degradado de su color.
void draw_art(QPainter& p, const QRectF& r, const QImage& icon, const QImage& cover, const QColor& tint, qreal radius) {
    p.save();
    QPainterPath clip;
    clip.addRoundedRect(r, radius, radius);
    p.setClipPath(clip);
    if (!cover.isNull()) {
        QSize s = cover.size().scaled(r.size().toSize(), Qt::KeepAspectRatioByExpanding);
        QRectF target(r.center().x() - s.width() / 2.0, r.center().y() - s.height() / 2.0, s.width(), s.height());
        p.setRenderHint(QPainter::SmoothPixmapTransform, true);
        p.drawImage(target, cover);
    } else {
        QLinearGradient grad(r.topLeft(), r.bottomRight());
        grad.setColorAt(0, tint.lighter(135));
        grad.setColorAt(1, tint.darker(220));
        p.fillRect(r, grad);
        if (!icon.isNull()) {
            // Iconos de píxeles: escala entera y sin suavizar para que se vean nítidos.
            int target = int(std::min(r.width(), r.height()) * 0.62);
            int scale = std::max(1, target / icon.width());
            int w = icon.width() * scale, h = icon.height() * scale;
            QRectF ir(r.center().x() - w / 2.0, r.center().y() - h / 2.0, w, h);
            p.setRenderHint(QPainter::SmoothPixmapTransform, false);
            // sombra suave
            p.setOpacity(0.35);
            p.drawImage(ir.translated(0, scale * 1.5), icon.convertToFormat(QImage::Format_Alpha8).convertToFormat(QImage::Format_ARGB32_Premultiplied).scaled(w, h));
            p.setOpacity(1.0);
            p.drawImage(ir, icon);
        }
    }
    p.restore();
}

void draw_badge(QPainter& p, const QPointF& pos, const QString& console, qreal height) {
    QFont f = p.font();
    f.setBold(true);
    f.setPixelSize(int(height * 0.6));
    p.setFont(f);
    QFontMetricsF fm(f);
    qreal w = fm.horizontalAdvance(console) + height * 0.8;
    QRectF r(pos, QSizeF(w, height));
    p.setPen(Qt::NoPen);
    p.setBrush(Theme::console_color(console));
    p.drawRoundedRect(r, height / 2, height / 2);
    p.setPen(Qt::white);
    p.drawText(r, Qt::AlignCenter, console);
}

} // namespace

// ==================================================================== Tema

namespace Theme {
QColor console_color(const QString& console) {
    if (console == "3DS") return QColor(214, 58, 72);
    if (console == T("DS")) return QColor(64, 112, 230);
    return QColor(110, 110, 120);
}
QColor accent() { return QColor(124, 92, 255); }
QColor background() { return QColor(16, 18, 26); }

QString played_text(qint64 seconds) {
    if (seconds < 60) return seconds > 0 ? QString(T("Menos de 1 min jugado")) : QString(T("Sin jugar"));
    qint64 h = seconds / 3600, m = (seconds % 3600) / 60;
    return h > 0 ? QString(T("%1 h %2 min jugadas")).arg(h).arg(m) : QString(T("%1 min jugados")).arg(m);
}

QString last_played_text(const QDateTime& when) {
    if (!when.isValid()) return QString();
    qint64 days = when.date().daysTo(QDate::currentDate());
    if (days <= 0) return T("hoy");
    if (days == 1) return T("ayer");
    if (days < 30) return QString(T("hace %1 días")).arg(days);
    return when.date().toString("d/M/yyyy");
}
} // namespace Theme

// ==================================================================== Filtro y orden

// Estrella de favorito: dorada con un círculo oscuro detrás para que se vea sobre cualquier portada.
void draw_star(QPainter& p, QPointF c, qreal r) {
    p.save();
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(15, 17, 24, 190));
    p.drawEllipse(c, r * 1.45, r * 1.45);
    QPolygonF star;
    for (int k = 0; k < 10; ++k) {
        const qreal pi = 3.14159265358979;
        qreal a = -pi / 2 + k * pi / 5, rr = k % 2 ? r * 0.45 : r;
        star << QPointF(c.x() + rr * std::cos(a), c.y() + rr * std::sin(a));
    }
    p.setBrush(QColor(255, 200, 60));
    p.drawPolygon(star);
    p.restore();
}

class GameFilter : public QSortFilterProxyModel {
public:
    using QSortFilterProxyModel::QSortFilterProxyModel;
    QString console;   // vacío = todas
    bool favorites = false; // solo los favoritos
    QString text;
    int mode = 0;      // 0 nombre, 1 jugado recientemente, 2 tiempo jugado
    void refresh() { invalidate(); sort(0); }

protected:
    bool filterAcceptsRow(int row, const QModelIndex& parent) const override {
        QModelIndex i = sourceModel()->index(row, 0, parent);
        if (!console.isEmpty() && i.data(ConsoleRole).toString() != console) return false;
        if (favorites && !i.data(FavoriteRole).toBool()) return false;
        return text.isEmpty() || i.data(SearchRole).toString().contains(text, Qt::CaseInsensitive);
    }
    bool lessThan(const QModelIndex& a, const QModelIndex& b) const override {
        auto by_title = [&] {
            return QString::localeAwareCompare(a.data(TitleRole).toString(), b.data(TitleRole).toString()) < 0;
        };
        if (mode == 1) {
            QDateTime da = a.data(LastRole).toDateTime(), db = b.data(LastRole).toDateTime();
            if (da.isValid() != db.isValid()) return da.isValid();
            if (da != db) return da > db;
        } else if (mode == 2) {
            qint64 sa = a.data(SecondsRole).toLongLong(), sb = b.data(SecondsRole).toLongLong();
            if (sa != sb) return sa > sb;
        }
        return by_title();
    }
};

// ==================================================================== Tarjetas

class GameDelegate : public QStyledItemDelegate {
public:
    GameDelegate(QListView* view) : QStyledItemDelegate(view), view_(view) {}
    bool list_mode = false;
    int card = 170;

    QSize sizeHint(const QStyleOptionViewItem&, const QModelIndex&) const override {
        if (list_mode) return QSize(std::max(200, view_->viewport()->width() - 8), 64);
        return QSize(card + 20, card + 66);
    }

    void paint(QPainter* p, const QStyleOptionViewItem& opt, const QModelIndex& i) const override {
        p->save();
        p->setRenderHint(QPainter::Antialiasing, true);
        bool selected = opt.state & QStyle::State_Selected;
        bool hover = opt.state & QStyle::State_MouseOver;
        QString console = i.data(ConsoleRole).toString();
        QImage icon = i.data(IconRole).value<QImage>();
        QImage cover = i.data(CoverRole).value<QImage>();
        QColor tint = i.data(TintRole).value<QColor>();
        QString title = i.data(TitleRole).toString();
        qint64 seconds = i.data(SecondsRole).toLongLong();
        QColor ring = Theme::console_color(console).lighter(130);

        if (list_mode) {
            QRectF r = QRectF(opt.rect).adjusted(4, 3, -4, -3);
            if (selected || hover) {
                p->setPen(selected ? QPen(ring, 2) : Qt::NoPen);
                p->setBrush(QColor(255, 255, 255, selected ? 22 : 12));
                p->drawRoundedRect(r, 8, 8);
            }
            QRectF art(r.left() + 8, r.top() + 5, r.height() - 10, r.height() - 10);
            draw_art(*p, art, icon, cover, tint, 6);
            QRectF text(art.right() + 14, r.top(), r.width() - art.width() - 300, r.height());
            QFont f = opt.font;
            f.setPixelSize(16);
            f.setBold(true);
            p->setFont(f);
            p->setPen(QColor(236, 238, 245));
            p->drawText(text.adjusted(0, 8, 0, -r.height() / 2 + 6), Qt::AlignLeft | Qt::AlignBottom,
                        QFontMetrics(f).elidedText(title, Qt::ElideRight, int(text.width())));
            f.setBold(false);
            f.setPixelSize(13);
            p->setFont(f);
            p->setPen(QColor(150, 155, 172));
            QString sub = i.data(PublisherRole).toString();
            p->drawText(text.adjusted(0, r.height() / 2 + 2, 0, 0), Qt::AlignLeft | Qt::AlignTop, sub);
            // derecha: tiempo y última vez
            QRectF right(r.right() - 280, r.top(), 200, r.height());
            QString last = Theme::last_played_text(i.data(LastRole).toDateTime());
            p->drawText(right, Qt::AlignRight | Qt::AlignVCenter,
                        Theme::played_text(seconds) + (last.isEmpty() ? "" : "\n" + QString(T("Última vez: ")) + last));
            draw_badge(*p, QPointF(r.right() - 64, r.center().y() - 11), console, 22);
            if (i.data(FavoriteRole).toBool()) draw_star(*p, QPointF(r.right() - 82, r.center().y()), 9);
            p->restore();
            return;
        }

        QRectF cell = QRectF(opt.rect).adjusted(10, 8, -10, -8);
        QRectF art(cell.left(), cell.top(), card, card);
        // tarjeta
        if (selected) {
            p->setPen(QPen(ring, 3));
            p->setBrush(Qt::NoBrush);
            p->drawRoundedRect(art.adjusted(-3, -3, 3, 3), 14, 14);
        }
        draw_art(*p, art, icon, cover, tint, 11);
        if (hover && !selected) {
            p->setPen(Qt::NoPen);
            p->setBrush(QColor(255, 255, 255, 22));
            p->drawRoundedRect(art, 11, 11);
        }
        draw_badge(*p, QPointF(art.left() + 8, art.bottom() - 30), console, 22);
        if (i.data(FavoriteRole).toBool()) draw_star(*p, QPointF(art.right() - 20, art.top() + 20), 13);

        // título (dos líneas como mucho) y tiempo jugado
        QFont f = opt.font;
        f.setPixelSize(card >= 200 ? 15 : 13);
        f.setBold(true);
        p->setFont(f);
        p->setPen(selected ? QColor(255, 255, 255) : QColor(222, 225, 235));
        QFontMetrics fm(f);
        QRectF tr(art.left(), art.bottom() + 6, card, fm.height() * 2 + 2);
        QString line1 = title, line2;
        // partir el título en dos líneas por palabras
        if (fm.horizontalAdvance(title) > card) {
            QStringList words = title.split(' ');
            line1.clear();
            int w = 0;
            for (; w < words.size(); ++w) {
                QString next = line1.isEmpty() ? words[w] : line1 + ' ' + words[w];
                if (fm.horizontalAdvance(next) > card && !line1.isEmpty()) break;
                line1 = next;
            }
            line2 = fm.elidedText(QStringList(words.mid(w)).join(' '), Qt::ElideRight, card);
            line1 = fm.elidedText(line1, Qt::ElideRight, card);
        }
        p->drawText(QRectF(tr.left(), tr.top(), card, fm.height()), Qt::AlignLeft | Qt::AlignTop, line1);
        if (!line2.isEmpty())
            p->drawText(QRectF(tr.left(), tr.top() + fm.height(), card, fm.height()), Qt::AlignLeft | Qt::AlignTop, line2);
        p->restore();
    }

private:
    QListView* view_;
};

// ==================================================================== Destacado

class HeroWidget : public QWidget {
public:
    HeroWidget(QWidget* parent) : QWidget(parent) {
        setMinimumHeight(250);
        setMaximumHeight(250);
        auto* layout = new QVBoxLayout(this);
        layout->setContentsMargins(40, 26, 300, 26);
        layout->setSpacing(8);
        auto* top = new QHBoxLayout();
        badge = new QLabel(this);
        played = new QLabel(this);
        played->setStyleSheet("color: rgba(235,238,248,0.85); font-size: 14px;");
        top->addWidget(badge);
        top->addSpacing(8);
        top->addWidget(played);
        top->addStretch(1);
        layout->addLayout(top);
        title = new QLabel(this);
        title->setStyleSheet("color: white; font-size: 34px; font-weight: 700;");
        title->setWordWrap(true);
        layout->addWidget(title);
        subtitle = new QLabel(this);
        subtitle->setStyleSheet("color: rgba(220,224,238,0.75); font-size: 15px;");
        layout->addWidget(subtitle);
        layout->addStretch(1);
        auto* row = new QHBoxLayout();
        play = new QPushButton(T("▶   Jugar"), this);
        play->setCursor(Qt::PointingHandCursor);
        play->setStyleSheet(QString("QPushButton { background: %1; color: white; border: none; border-radius: 19px;"
                                    " padding: 10px 30px; font-size: 16px; font-weight: 700; }"
                                    "QPushButton:hover { background: %2; }")
                                .arg(Theme::accent().name(), Theme::accent().lighter(115).name()));
        more = new QToolButton(this);
        more->setText("⋯");
        more->setPopupMode(QToolButton::InstantPopup);
        more->setCursor(Qt::PointingHandCursor);
        more->setStyleSheet("QToolButton { background: rgba(255,255,255,0.10); color: white; border: none;"
                            " border-radius: 22px; min-width: 44px; min-height: 44px; font-size: 18px; }"
                            "QToolButton:hover { background: rgba(255,255,255,0.18); }"
                            "QToolButton::menu-indicator { image: none; }");
        row->addWidget(play);
        row->addSpacing(10);
        row->addWidget(more);
        row->addStretch(1);
        layout->addLayout(row);
    }

    void set_game(const QModelIndex& i) {
        has_game_ = i.isValid();
        badge->setVisible(has_game_);
        played->setVisible(has_game_);
        play->setVisible(has_game_);
        more->setVisible(has_game_);
        if (!has_game_) {
            title->setText(T("Tu biblioteca"));
            subtitle->setText(T("Elige tu carpeta de juegos o arrastra aquí un juego de DS o 3DS."));
            icon_ = cover_ = QImage();
            background_ = QImage();
            update();
            return;
        }
        QString console = i.data(ConsoleRole).toString();
        badge->setText(console);
        badge->setStyleSheet(QString("background: %1; color: white; border-radius: 10px; padding: 3px 10px;"
                                     " font-weight: 700; font-size: 12px;").arg(Theme::console_color(console).name()));
        QString when = Theme::last_played_text(i.data(LastRole).toDateTime());
        played->setText(Theme::played_text(i.data(SecondsRole).toLongLong()) +
                        (when.isEmpty() ? QString() : T("  ·  Última vez: ") + when));
        title->setText(i.data(TitleRole).toString());
        QString sub = i.data(SubtitleRole).toString();
        QString pub = i.data(PublisherRole).toString();
        QStringList parts{sub, pub, i.data(VersionRole).toString()};
        parts.removeAll(QString());
        subtitle->setText(parts.join("  ·  "));
        icon_ = i.data(IconRole).value<QImage>();
        cover_ = i.data(CoverRole).value<QImage>();
        tint_ = i.data(TintRole).value<QColor>();
        // Fondo: la imagen del juego muy ampliada y desenfocada.
        QImage src = !cover_.isNull() ? cover_ : icon_;
        background_ = src.isNull() ? QImage()
                                   : src.convertToFormat(QImage::Format_ARGB32)
                                         .scaled(5, 3, Qt::IgnoreAspectRatio, Qt::SmoothTransformation)
                                         .scaled(200, 120, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
        update();
    }

    QLabel *badge, *played, *title, *subtitle;
    QPushButton* play;
    QToolButton* more;

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        QRectF r = rect();
        p.fillRect(r, Theme::background());
        if (!background_.isNull()) {
            p.setOpacity(0.55);
            p.setRenderHint(QPainter::SmoothPixmapTransform, true);
            p.drawImage(r, background_);
            p.setOpacity(1.0);
        } else if (has_game_) {
            p.fillRect(r, tint_.darker(200));
        }
        // degradados para que el texto se lea
        QLinearGradient left(r.topLeft(), r.topRight());
        QColor bg = Theme::background();
        left.setColorAt(0.0, QColor(bg.red(), bg.green(), bg.blue(), 235));
        left.setColorAt(0.55, QColor(bg.red(), bg.green(), bg.blue(), 150));
        left.setColorAt(1.0, QColor(bg.red(), bg.green(), bg.blue(), 60));
        p.fillRect(r, left);
        QLinearGradient bottom(r.topLeft(), r.bottomLeft());
        bottom.setColorAt(0.6, QColor(bg.red(), bg.green(), bg.blue(), 0));
        bottom.setColorAt(1.0, bg);
        p.fillRect(r, bottom);
        // la portada o el icono, nítidos, a la derecha
        if (has_game_) {
            qreal size = r.height() - 52;
            QRectF art(r.right() - size - 48, r.top() + 26, size, size);
            p.setPen(Qt::NoPen);
            p.setBrush(QColor(0, 0, 0, 90));
            p.drawRoundedRect(art.translated(0, 6), 14, 14);
            draw_art(p, art, icon_, cover_, tint_, 14);
        }
    }

private:
    bool has_game_ = false;
    QImage icon_, cover_, background_;
    QColor tint_;
};

// ==================================================================== Página

namespace {
QString pill_style() {
    return "QPushButton { background: transparent; color: rgba(230,233,243,0.8); border: none; border-radius: 15px;"
           " padding: 6px 16px; font-size: 14px; font-weight: 600; }"
           "QPushButton:hover { color: white; background: rgba(255,255,255,0.08); }"
           "QPushButton:checked { background: white; color: #10121a; }";
}
QString tool_style() {
    return "QToolButton { background: rgba(255,255,255,0.06); color: rgba(230,233,243,0.85); border: none;"
           " border-radius: 8px; padding: 6px 10px; font-size: 15px; }"
           "QToolButton:hover { background: rgba(255,255,255,0.12); }"
           "QToolButton:checked { background: rgba(255,255,255,0.20); color: white; }";
}
QString combo_style() {
    return "QComboBox { background: rgba(255,255,255,0.06); color: #e6e9f3; border: 1px solid rgba(255,255,255,0.08);"
           " border-radius: 8px; padding: 5px 10px; min-width: 120px; }"
           "QComboBox:hover { background: rgba(255,255,255,0.10); }"
           "QComboBox::drop-down { border: none; width: 20px; }";
}
} // namespace

LibraryPage::LibraryPage(QSettings& settings, QWidget* parent) : QWidget(parent), settings_(settings) {
    setAutoFillBackground(true);
    QPalette pal = palette();
    pal.setColor(QPalette::Window, Theme::background());
    setPalette(pal);

    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->setSpacing(0);

    // ---- Barra superior: pestañas y búsqueda
    auto* bar = new QWidget(this);
    auto* bl = new QHBoxLayout(bar);
    bl->setContentsMargins(24, 12, 24, 8);
    auto* pills = new QWidget(bar);
    pills->setStyleSheet("background: rgba(255,255,255,0.06); border-radius: 18px;");
    auto* pl = new QHBoxLayout(pills);
    pl->setContentsMargins(4, 3, 4, 3);
    pl->setSpacing(2);
    tabs_ = new QButtonGroup(this);
    const char* names[4] = {N("Todos"), "DS", "3DS", N("★ Favoritos")};
    for (int t = 0; t < 4; ++t) {
        auto* b = new QPushButton(T(names[t]), pills);
        b->setCheckable(true);
        b->setCursor(Qt::PointingHandCursor);
        b->setStyleSheet(pill_style());
        tabs_->addButton(b, t);
        pl->addWidget(b);
    }
    bl->addWidget(pills);
    bl->addStretch(1);
    search_ = new QLineEdit(bar);
    search_->setPlaceholderText(T("Buscar   (Ctrl+F)"));
    search_->setClearButtonEnabled(true);
    search_->setFixedWidth(300);
    search_->setStyleSheet("QLineEdit { background: rgba(255,255,255,0.06); color: #e6e9f3;"
                           " border: 1px solid rgba(255,255,255,0.10); border-radius: 16px; padding: 6px 14px; }"
                           "QLineEdit:focus { border-color: " + Theme::accent().name() + "; }");
    search_->installEventFilter(this);
    bl->addWidget(search_);
    outer->addWidget(bar);

    // ---- Destacado
    hero_ = new HeroWidget(this);
    outer->addWidget(hero_);

    // ---- Barra de la lista
    auto* section = new QWidget(this);
    auto* sl = new QHBoxLayout(section);
    sl->setContentsMargins(30, 6, 24, 6);
    auto* heading = new QLabel(T("Biblioteca"), section);
    heading->setStyleSheet("color: white; font-size: 20px; font-weight: 700;");
    count_ = new QLabel(section);
    count_->setStyleSheet("color: rgba(220,224,238,0.6); font-size: 13px;");
    sl->addWidget(heading);
    sl->addSpacing(8);
    sl->addWidget(count_, 0, Qt::AlignBottom);
    sl->addStretch(1);
    sort_ = new QComboBox(section);
    sort_->addItems({T("Ordenar: nombre"), T("Ordenar: jugado hace poco"), T("Ordenar: más jugado")});
    sort_->setStyleSheet(combo_style());
    size_ = new QComboBox(section);
    size_->addItems({T("Portadas pequeñas"), T("Portadas medianas"), T("Portadas grandes")});
    size_->setStyleSheet(combo_style());
    grid_button_ = new QToolButton(section);
    grid_button_->setText("▦");
    grid_button_->setToolTip(T("Cuadrícula"));
    list_button_ = new QToolButton(section);
    list_button_->setText("☰");
    list_button_->setToolTip(T("Lista"));
    for (QToolButton* b : {grid_button_, list_button_}) {
        b->setCheckable(true);
        b->setAutoExclusive(true);
        b->setStyleSheet(tool_style());
    }
    auto* reload = new QToolButton(section);
    reload->setText("⟳");
    reload->setToolTip(T("Recargar los juegos (Ctrl+R)"));
    reload->setStyleSheet(tool_style());
    connect(reload, &QToolButton::clicked, this, &LibraryPage::reload_requested);
    auto* folder = new QToolButton(section);
    folder->setText("📁");
    folder->setToolTip(T("Cambiar la carpeta de juegos"));
    folder->setStyleSheet(tool_style());
    connect(folder, &QToolButton::clicked, this, &LibraryPage::choose_folder_requested);
    sl->addWidget(sort_);
    sl->addWidget(size_);
    sl->addWidget(grid_button_);
    sl->addWidget(list_button_);
    sl->addWidget(reload);
    sl->addWidget(folder);
    outer->addWidget(section);

    // ---- Lista de juegos (o aviso si no hay)
    auto* body = new QWidget(this);
    body_ = new QStackedLayout(body);
    model_ = new QStandardItemModel(this);
    filter_ = new GameFilter(this);
    filter_->setSourceModel(model_);
    view_ = new QListView(body);
    view_->setModel(filter_);
    delegate_ = new GameDelegate(view_);
    view_->setItemDelegate(delegate_);
    view_->setFrameShape(QFrame::NoFrame);
    view_->setMouseTracking(true);
    view_->setUniformItemSizes(true);
    view_->setMovement(QListView::Static);
    view_->setResizeMode(QListView::Adjust);
    view_->setSelectionMode(QAbstractItemView::SingleSelection);
    view_->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    view_->verticalScrollBar()->setSingleStep(24);
    view_->setContextMenuPolicy(Qt::CustomContextMenu);
    view_->setStyleSheet("QListView { background: transparent; outline: none; padding: 0 18px; }"
                         "QScrollBar:vertical { background: transparent; width: 10px; }"
                         "QScrollBar::handle:vertical { background: rgba(255,255,255,0.18); border-radius: 5px; min-height: 40px; }"
                         "QScrollBar::add-line, QScrollBar::sub-line { height: 0; }");
    body_->addWidget(view_);

    empty_box_ = new QWidget(body);
    auto* el = new QVBoxLayout(empty_box_);
    el->addStretch(1);
    empty_ = new QLabel(empty_box_);
    empty_->setAlignment(Qt::AlignCenter);
    empty_->setWordWrap(true);
    empty_->setStyleSheet("color: rgba(220,224,238,0.7); font-size: 15px;");
    el->addWidget(empty_);
    empty_button_ = new QPushButton(T("Elegir carpeta de juegos…"), empty_box_);
    empty_button_->setStyleSheet(QString("QPushButton { background: %1; color: white; border: none; border-radius: 16px;"
                                         " padding: 8px 22px; font-weight: 700; }").arg(Theme::accent().name()));
    connect(empty_button_, &QPushButton::clicked, this, &LibraryPage::choose_folder_requested);
    el->addWidget(empty_button_, 0, Qt::AlignHCenter);
    el->addStretch(2);
    body_->addWidget(empty_box_);
    outer->addWidget(body, 1);

    auto* hint = new QLabel(T("Doble clic o Intro para jugar  ·  Clic derecho para más opciones  ·  "
                            "Arrastra aquí una carpeta o un juego"), this);
    hint->setStyleSheet("color: rgba(220,224,238,0.45); font-size: 12px; padding: 6px 30px 10px 30px;");
    outer->addWidget(hint);
    hint_ = hint;
    pad_hint_ = new QLabel(T("Ⓐ Jugar    Ⓨ Favorito    LB / RB Pestañas    Botón Xbox en el juego: menú"), this);
    pad_hint_->setAlignment(Qt::AlignCenter);
    pad_hint_->setStyleSheet("color: rgba(235,238,248,0.85); font-size: 22px; padding: 10px 30px 18px 30px;");
    pad_hint_->hide();
    outer->addWidget(pad_hint_);

    // ---- Conexiones
    connect(view_, &QListView::activated, this, [this](const QModelIndex& i) {
        emit launch_requested(i.data(PathRole).toString());
    });
    connect(view_->selectionModel(), &QItemSelectionModel::currentChanged, this, [this] { update_hero(); });
    connect(view_, &QListView::customContextMenuRequested, this, [this](const QPoint& pos) {
        QModelIndex i = view_->indexAt(pos);
        if (!i.isValid()) return;
        view_->setCurrentIndex(i);
        QMenu* menu = game_menu(i.data(PathRole).toString());
        menu->exec(view_->viewport()->mapToGlobal(pos));
        menu->deleteLater();
    });
    connect(hero_->play, &QPushButton::clicked, this, [this] {
        if (!selected_path().isEmpty()) emit launch_requested(selected_path());
    });
    auto* hero_menu = new QMenu(this);
    hero_->more->setMenu(hero_menu);
    connect(hero_menu, &QMenu::aboutToShow, this, [this, hero_menu] {
        hero_menu->clear();
        qDeleteAll(hero_menu->findChildren<QMenu*>(QString(), Qt::FindDirectChildrenOnly));
        fill_game_menu(hero_menu, selected_path());
    });
    connect(tabs_, &QButtonGroup::idClicked, this, [this](int id) {
        settings_.setValue("biblioteca/pestana", id);
        apply_view_settings();
    });
    connect(search_, &QLineEdit::textChanged, this, [this](const QString& t) {
        filter_->text = t.trimmed();
        filter_->refresh();
        update_count();
        if (!view_->currentIndex().isValid() && filter_->rowCount() > 0) view_->setCurrentIndex(filter_->index(0, 0));
    });
    connect(sort_, &QComboBox::currentIndexChanged, this, [this](int i) {
        settings_.setValue("biblioteca/orden", i);
        apply_view_settings();
    });
    connect(size_, &QComboBox::currentIndexChanged, this, [this](int i) {
        settings_.setValue("biblioteca/tamano", i);
        apply_view_settings();
    });
    connect(grid_button_, &QToolButton::clicked, this, [this] {
        settings_.setValue("biblioteca/vista", "cuadricula");
        apply_view_settings();
    });
    connect(list_button_, &QToolButton::clicked, this, [this] {
        settings_.setValue("biblioteca/vista", "lista");
        apply_view_settings();
    });
    auto* find = new QShortcut(QKeySequence::Find, this);
    connect(find, &QShortcut::activated, this, [this] { search_->setFocus(); search_->selectAll(); });

    // Ajustes guardados de la vista
    QSignalBlocker b1(sort_), b2(size_);
    int tab = std::clamp(settings_.value("biblioteca/pestana", 0).toInt(), 0, 3);
    tabs_->button(tab)->setChecked(true);
    sort_->setCurrentIndex(std::clamp(settings_.value("biblioteca/orden", 0).toInt(), 0, 2));
    size_->setCurrentIndex(std::clamp(settings_.value("biblioteca/tamano", 1).toInt(), 0, 2));
    bool list = settings_.value("biblioteca/vista").toString() == "lista";
    (list ? list_button_ : grid_button_)->setChecked(true);
    apply_view_settings();
}

void LibraryPage::apply_view_settings() {
    const char* consoles[4] = {"", "DS", "3DS", ""};
    QString path = selected_path();
    filter_->console = consoles[std::max(0, tabs_->checkedId())];
    filter_->favorites = tabs_->checkedId() == 3;
    filter_->mode = sort_->currentIndex();
    delegate_->card = kCardSizes[size_->currentIndex()];
    delegate_->list_mode = list_button_->isChecked();
    if (delegate_->list_mode) {
        view_->setViewMode(QListView::ListMode);
        view_->setFlow(QListView::TopToBottom);
        view_->setWrapping(false);
        view_->setSpacing(0);
    } else {
        view_->setViewMode(QListView::IconMode);
        view_->setFlow(QListView::LeftToRight);
        view_->setWrapping(true);
        view_->setSpacing(0);
    }
    view_->setMovement(QListView::Static);
    view_->setResizeMode(QListView::Adjust);
    filter_->refresh();
    view_->doItemsLayout();
    if (!path.isEmpty()) select(path);
    if (!view_->currentIndex().isValid() && filter_->rowCount() > 0) view_->setCurrentIndex(filter_->index(0, 0));
    update_count();
    update_hero();
}

void LibraryPage::set_games(const QList<LibraryGame>& games, const QString& folder) {
    QString keep = selected_path();
    folder_ = folder;
    model_->clear();
    for (const LibraryGame& g : games) {
        auto* item = new QStandardItem();
        item->setEditable(false);
        item->setData(g.path, PathRole);
        item->setData(g.console, ConsoleRole);
        item->setData(g.title, TitleRole);
        item->setData(g.subtitle, SubtitleRole);
        item->setData(g.publisher, PublisherRole);
        item->setData(g.version, VersionRole);
        item->setData(g.icon, IconRole);
        item->setData(g.cover, CoverRole);
        item->setData(g.seconds, SecondsRole);
        item->setData(g.last_played, LastRole);
        item->setData(icon_tint(g.icon), TintRole);
        item->setData(is_favorite(g.path), FavoriteRole);
        item->setData(g.title + " " + g.subtitle + " " + g.publisher + " " + QFileInfo(g.path).fileName(), SearchRole);
        item->setToolTip((g.version.isEmpty() ? QString() : g.version + "\n") + QDir::toNativeSeparators(g.path));
        model_->appendRow(item);
    }
    filter_->refresh();
    if (!keep.isEmpty()) select(keep);
    if (!view_->currentIndex().isValid() && filter_->rowCount() > 0) view_->setCurrentIndex(filter_->index(0, 0));

    bool empty = games.isEmpty();
    body_->setCurrentWidget(empty ? empty_box_ : static_cast<QWidget*>(view_));
    empty_->setText(folder.isEmpty()
        ? T("Todavía no hay carpeta de juegos.\nElige la carpeta donde guardas tus juegos de DS y 3DS, o arrástrala a esta ventana.")
        : QString(T("No hay juegos de DS ni de 3DS en\n%1")).arg(QDir::toNativeSeparators(folder)));
    empty_button_->setText(folder.isEmpty() ? T("Elegir carpeta de juegos…") : T("Elegir otra carpeta…"));
    update_count();
    update_hero();
}

void LibraryPage::select(const QString& path) {
    for (int r = 0; r < filter_->rowCount(); ++r) {
        QModelIndex i = filter_->index(r, 0);
        if (QFileInfo(i.data(PathRole).toString()) == QFileInfo(path)) {
            view_->setCurrentIndex(i);
            view_->scrollTo(i);
            return;
        }
    }
}

QString LibraryPage::selected_path() const {
    QModelIndex i = view_ ? view_->currentIndex() : QModelIndex();
    return i.isValid() ? i.data(PathRole).toString() : QString();
}

void LibraryPage::focus_list() { view_->setFocus(); }

void LibraryPage::show_note(const QString& text) {
    count_->setText(text);
    QTimer::singleShot(4000, this, [this, text] { if (count_->text() == text) update_count(); });
}

void LibraryPage::update_hero() { hero_->set_game(view_->currentIndex()); }

void LibraryPage::update_count() {
    int shown = filter_->rowCount(), total = model_->rowCount();
    QString n = shown == 1 ? T("1 juego") : QString(T("%1 juegos")).arg(shown);
    count_->setText(shown == total ? n : QString(T("%1 de %2")).arg(n).arg(total));
}

QMenu* LibraryPage::game_menu(const QString& path) {
    auto* menu = new QMenu(this);
    fill_game_menu(menu, path);
    return menu;
}

void LibraryPage::fill_game_menu(QMenu* menu, const QString& path) {
    if (path.isEmpty()) return;
    bool has_cover = false;
    QString console;
    for (int r = 0; r < model_->rowCount(); ++r)
        if (model_->item(r)->data(PathRole).toString() == path) {
            has_cover = !model_->item(r)->data(CoverRole).value<QImage>().isNull();
            console = model_->item(r)->data(ConsoleRole).toString();
        }
    auto add = [this, path](QMenu* m, const QString& text, GameAction action) {
        connect(m->addAction(text), &QAction::triggered, this,
                [this, path, action] { emit game_action_requested(path, action); });
    };

    connect(menu->addAction(T("▶  Jugar")), &QAction::triggered, this, [this, path] { emit launch_requested(path); });
    menu->addSeparator();
    add(menu, T("Ajustes de este juego…"), GameAction::Settings);
    add(menu, T("Trucos…"), GameAction::Cheats);
    add(menu, T("Abrir la partida guardada"), GameAction::OpenSaves);

    QMenu* folders = menu->addMenu(T("Abrir carpeta"));
    connect(folders->addAction(T("Del juego")), &QAction::triggered, this,
            [this, path] { emit open_folder_requested(path); });
    add(folders, T("De todas las partidas"), GameAction::OpenAllSaves);
    add(folders, T("De las copias de seguridad"), GameAction::OpenBackups);

    if (console == "3DS") {
        QMenu* updates = menu->addMenu(T("Instalar juegos, actualizaciones y DLC"));
        add(updates, T("Instalar .cia…"), GameAction::InstallCia);
    }
    add(menu, T("Crear acceso directo en el escritorio"), GameAction::Shortcut);
    menu->addSeparator();

    connect(menu->addAction(is_favorite(path) ? T("★  Quitar de favoritos") : T("☆  Añadir a favoritos")), &QAction::triggered, this,
            [this, path] { toggle_favorite(path); });
    QMenu* art = menu->addMenu(T("Portada"));
    connect(art->addAction(T("Elegir portada…")), &QAction::triggered, this, [this, path] { emit set_cover_requested(path); });
    QAction* remove = art->addAction(T("Quitar portada"));
    remove->setEnabled(has_cover);
    connect(remove, &QAction::triggered, this, [this, path] { emit remove_cover_requested(path); });
    add(menu, T("Copiar ID del juego"), GameAction::CopyId);
    menu->addSeparator();
    add(menu, T("Quitar de la biblioteca"), GameAction::Remove);
    if (!installed_id(path.toStdString()).empty()) add(menu, T("Desinstalar…"), GameAction::Uninstall);
}

void LibraryPage::pad_move(int key) {
    if (filter_->rowCount() == 0) return;
    if (!view_->currentIndex().isValid()) { view_->setCurrentIndex(filter_->index(0, 0)); return; }
    QKeyEvent press(QEvent::KeyPress, key, Qt::NoModifier);
    QApplication::sendEvent(view_, &press);
}

void LibraryPage::pad_tab(int delta) {
    int id = (std::max(0, tabs_->checkedId()) + delta + 4) % 4;
    tabs_->button(id)->setChecked(true);
    settings_.setValue("biblioteca/pestana", id);
    apply_view_settings();
}

void LibraryPage::pad_accept() {
    if (!selected_path().isEmpty()) emit launch_requested(selected_path());
}

bool LibraryPage::eventFilter(QObject* obj, QEvent* e) {
    if (obj == search_ && e->type() == QEvent::KeyPress) {
        auto* k = static_cast<QKeyEvent*>(e);
        if (k->key() == Qt::Key_Down || k->key() == Qt::Key_Return || k->key() == Qt::Key_Enter) {
            view_->setFocus();
            if (k->key() != Qt::Key_Down) pad_accept();
            return true;
        }
        if (k->key() == Qt::Key_Escape) {
            search_->clear();
            view_->setFocus();
            return true;
        }
    }
    return QWidget::eventFilter(obj, e);
}

// ==================================================================== Favoritos

static QString favorite_key(const QString& path) {
    const std::string id = installed_id(path.toStdString()); // los instalados, por su número: no dependen de la carpeta
    return id.empty() ? QFileInfo(path).absoluteFilePath().toLower() : QString::fromStdString("instalado:" + id);
}

bool LibraryPage::is_favorite(const QString& path) const {
    return settings_.value("biblioteca/favoritos").toStringList().contains(favorite_key(path));
}

void LibraryPage::toggle_favorite(const QString& path) {
    if (path.isEmpty()) return;
    QStringList list = settings_.value("biblioteca/favoritos").toStringList();
    QString key = favorite_key(path);
    bool now = !list.contains(key);
    if (now) list << key; else list.removeAll(key);
    settings_.setValue("biblioteca/favoritos", list);
    for (int r = 0; r < model_->rowCount(); ++r)
        if (favorite_key(model_->item(r)->data(PathRole).toString()) == key) model_->item(r)->setData(now, FavoriteRole);
    filter_->refresh();
    if (!view_->currentIndex().isValid() && filter_->rowCount() > 0) view_->setCurrentIndex(filter_->index(0, 0));
    update_count();
    view_->viewport()->update();
}

void LibraryPage::pad_favorite() { toggle_favorite(selected_path()); }

// ==================================================================== Modo sofá

void LibraryPage::set_couch(bool on) {
    couch_ = on;
    hint_->setVisible(!on);
    pad_hint_->setVisible(on);
    QSignalBlocker block(size_); // no se guarda: al salir vuelve el tamaño elegido
    size_->setCurrentIndex(on ? size_->count() - 1 : std::clamp(settings_.value("biblioteca/tamano", 1).toInt(), 0, size_->count() - 1));
    apply_view_settings();
    view_->setFocus();
}
