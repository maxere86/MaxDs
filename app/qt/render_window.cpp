#include "tr.h"
#include "render_window.h"

#include <QImage>
#include <QKeyEvent>
#include <QMouseEvent>
#include "motion.h"
#include <cstdio>
#include <vector>
#ifdef _WIN32
#include <windows.h>
#endif

#include "main_window.h"

namespace {
void* gl_proc(const char* name) {
    QOpenGLContext* ctx = QOpenGLContext::currentContext();
    void* p = ctx ? reinterpret_cast<void*>(ctx->getProcAddress(name)) : nullptr;
#ifdef _WIN32
    // Las funciones de OpenGL 1.1 no las da wglGetProcAddress: están en opengl32.dll.
    if (!p) p = reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"opengl32.dll"), name));
#endif
    return p;
}
} // namespace

RenderWindow::RenderWindow(MainWindow* owner) : owner_(owner) {
    setSurfaceType(QWindow::OpenGLSurface);
    QSurfaceFormat fmt;
    fmt.setRenderableType(QSurfaceFormat::OpenGL);
    fmt.setProfile(QSurfaceFormat::CoreProfile);
    fmt.setVersion(4, 6);
    fmt.setSwapInterval(0); // el ritmo lo marca el bucle de emulación
    fmt.setSwapBehavior(QSurfaceFormat::DoubleBuffer);
    setFormat(fmt);
}

// La ventana principal cierra el juego y libera los recursos de OpenGL antes de destruirnos.
RenderWindow::~RenderWindow() {
    if (context_) context_->doneCurrent();
}

bool RenderWindow::init_gl(QString& error) {
    // La versión más alta posible: Azahar necesita 4.3.
    static const int versions[][2] = {{4, 6}, {4, 5}, {4, 3}, {3, 3}};
    for (const auto& v : versions) {
        QSurfaceFormat fmt = format();
        fmt.setVersion(v[0], v[1]);
        auto* ctx = new QOpenGLContext(this);
        ctx->setFormat(fmt);
        if (ctx->create() && ctx->makeCurrent(this)) { context_ = ctx; break; }
        delete ctx;
    }
    if (!context_) {
        error = T("no se pudo crear un contexto OpenGL 3.3 o superior");
        return false;
    }
    EmuSession& s = owner_->session();
    std::string err;
    if (!s.video.init(&gl_proc, err)) {
        error = QString::fromStdString(err);
        return false;
    }
    s.set_gl_loader(&gl_proc);
    gl_ready_ = true;
    return true;
}

bool RenderWindow::make_current() {
    return context_ && context_->makeCurrent(this);
}

QSize RenderWindow::pixel_size() const {
    return QSize(qRound(width() * devicePixelRatio()), qRound(height() * devicePixelRatio()));
}

void RenderWindow::present(const QString& capture_path) {
    if (!gl_ready_ || !isExposed() || !make_current()) return;
    QSize px = pixel_size();
    Video& video = owner_->session().video;
    video.draw(px.width(), px.height(), context_->defaultFramebufferObject(), region_);
    if (!capture_path.isEmpty()) {
        std::vector<uint8_t> rgba;
        if (video.read_pixels(px.width(), px.height(), rgba)) {
            QImage img(rgba.data(), px.width(), px.height(), px.width() * 4, QImage::Format_RGBA8888);
            bool ok = img.convertToFormat(QImage::Format_RGB32).save(capture_path);
            std::printf("Captura %s: %s\n", ok ? "guardada" : "FALLÓ", capture_path.toUtf8().constData());
        }
    }
    context_->swapBuffers(this);
}

bool RenderWindow::render_game_image(int width, int height, std::vector<uint8_t>& rgba) {
    if (!gl_ready_ || !make_current()) return false;
    return owner_->session().video.capture_game(width, height, rgba);
}

void RenderWindow::exposeEvent(QExposeEvent*) { owner_->render_requested(); }
void RenderWindow::resizeEvent(QResizeEvent*) { owner_->render_requested(); }

void RenderWindow::keyPressEvent(QKeyEvent* e) { owner_->handle_key(e, true); }
void RenderWindow::keyReleaseEvent(QKeyEvent* e) { owner_->handle_key(e, false); }

void RenderWindow::send_pointer(QMouseEvent* e, bool down) {
    if (region_ != 0) return; // la táctil está en la otra ventana
    QPointF p = e->position() * devicePixelRatio();
    owner_->session().input.set_pointer(int(p.x()), int(p.y()), down);
}
// Clic izquierdo: pantalla táctil. Clic derecho y arrastrar: inclinar la consola (giroscopio).
void RenderWindow::mousePressEvent(QMouseEvent* e) {
    if (e->button() == Qt::LeftButton) send_pointer(e, true);
    if (e->button() == Qt::RightButton) Motion::begin_tilt(int(e->position().x()), int(e->position().y()));
}
void RenderWindow::mouseReleaseEvent(QMouseEvent* e) {
    if (e->button() == Qt::LeftButton) send_pointer(e, false);
    if (e->button() == Qt::RightButton) Motion::end_tilt();
}
void RenderWindow::mouseMoveEvent(QMouseEvent* e) {
    send_pointer(e, (e->buttons() & Qt::LeftButton) != 0);
    if (e->buttons() & Qt::RightButton) Motion::tilt(int(e->position().x()), int(e->position().y()));
}
void RenderWindow::focusOutEvent(QFocusEvent*) {
    owner_->session().input.release_all();
    emit focus_lost();
}

// ==================================================================== Pantalla inferior aparte

BottomScreenWindow::BottomScreenWindow(MainWindow* owner, RenderWindow* main) : owner_(owner), main_(main) {
    setSurfaceType(QWindow::OpenGLSurface);
    setFormat(main->context() ? main->context()->format() : main->format());
    setTitle(T("Pantalla inferior - larpDs+"));
}

BottomScreenWindow::~BottomScreenWindow() {
    if (context_ && vao_ && context_->makeCurrent(this)) {
        owner_->session().video.delete_vao(vao_);
        context_->doneCurrent();
    }
}

bool BottomScreenWindow::ensure_gl() {
    if (context_) return context_->makeCurrent(this);
    if (!main_->context()) return false;
    auto* ctx = new QOpenGLContext(this);
    ctx->setFormat(main_->context()->format());
    ctx->setShareContext(main_->context()); // misma textura que dibuja el núcleo
    if (!ctx->create() || !ctx->makeCurrent(this)) {
        delete ctx;
        std::printf("No se pudo crear el contexto OpenGL de la pantalla inferior\n");
        return false;
    }
    context_ = ctx;
    vao_ = owner_->session().video.create_vao();
    return true;
}

void BottomScreenWindow::present(const QString& capture_path) {
    if (!isExposed() || !ensure_gl()) return;
    QSize px(qRound(width() * devicePixelRatio()), qRound(height() * devicePixelRatio()));
    Video& video = owner_->session().video;
    video.draw(px.width(), px.height(), context_->defaultFramebufferObject(), Video::RegionBottom, vao_);
    if (!capture_path.isEmpty()) {
        std::vector<uint8_t> rgba;
        if (video.read_pixels(px.width(), px.height(), rgba)) {
            QImage img(rgba.data(), px.width(), px.height(), px.width() * 4, QImage::Format_RGBA8888);
            bool ok = img.convertToFormat(QImage::Format_RGB32).save(capture_path);
            std::printf("Captura %s: %s\n", ok ? "guardada" : "FALLÓ", capture_path.toUtf8().constData());
        }
    }
    context_->swapBuffers(this);
    main_->make_current(); // el núcleo sigue trabajando en el contexto principal
}

bool BottomScreenWindow::event(QEvent* e) {
    if (e->type() == QEvent::Close) emit closed();
    return QWindow::event(e);
}

void BottomScreenWindow::exposeEvent(QExposeEvent*) { present(); }
void BottomScreenWindow::resizeEvent(QResizeEvent*) { present(); }
void BottomScreenWindow::keyPressEvent(QKeyEvent* e) {
    if (e->key() == Qt::Key_F11 && !e->isAutoRepeat()) { // pantalla completa de esta ventana
        if (visibility() == QWindow::FullScreen) showNormal();
        else showFullScreen();
        return;
    }
    owner_->handle_key(e, true);
}
void BottomScreenWindow::keyReleaseEvent(QKeyEvent* e) { owner_->handle_key(e, false); }

void BottomScreenWindow::send_pointer(QMouseEvent* e, bool down) {
    QPointF p = e->position() * devicePixelRatio();
    owner_->session().input.set_pointer(int(p.x()), int(p.y()), down);
}
void BottomScreenWindow::mousePressEvent(QMouseEvent* e) {
    if (e->button() == Qt::LeftButton) send_pointer(e, true);
}
void BottomScreenWindow::mouseReleaseEvent(QMouseEvent* e) {
    if (e->button() == Qt::LeftButton) send_pointer(e, false);
}
void BottomScreenWindow::mouseMoveEvent(QMouseEvent* e) {
    send_pointer(e, (e->buttons() & Qt::LeftButton) != 0);
}
void BottomScreenWindow::mouseDoubleClickEvent(QMouseEvent* e) {
    if (e->button() == Qt::LeftButton) send_pointer(e, true); // un doble toque sigue siendo un toque
}
