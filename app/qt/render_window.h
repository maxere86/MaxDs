// Superficie OpenGL donde se dibuja el juego (dentro de la ventana principal de Qt).
// Tiene su propio contexto OpenGL 4.x core: lo comparten nuestro dibujo y el núcleo (Azahar).
#pragma once

#include <QOpenGLContext>
#include <QWindow>

class MainWindow;

class RenderWindow : public QWindow {
    Q_OBJECT
public:
    explicit RenderWindow(MainWindow* owner);
    ~RenderWindow() override;

    // Crea el contexto y deja listo el dibujo. Llamar con la ventana ya creada.
    bool init_gl(QString& error);
    bool make_current();
    // Dibuja el último fotograma y lo muestra. Si `capture_path` no está vacío, guarda la imagen.
    void present(const QString& capture_path = QString());
    // Imagen del juego (sin bandas negras ni avisos) a ese tamaño, RGBA de arriba abajo.
    bool render_game_image(int width, int height, std::vector<uint8_t>& rgba);

    QOpenGLContext* context() const { return context_; }
    // Con las pantallas separadas, aquí solo va la de arriba y el ratón no toca nada.
    void set_region(int region) { region_ = region; }

    // Tamaño en píxeles reales.
    QSize pixel_size() const;

signals:
    void focus_lost();

protected:
    void exposeEvent(QExposeEvent* e) override;
    void resizeEvent(QResizeEvent* e) override;
    void keyPressEvent(QKeyEvent* e) override;
    void keyReleaseEvent(QKeyEvent* e) override;
    void mousePressEvent(QMouseEvent* e) override;
    void mouseReleaseEvent(QMouseEvent* e) override;
    void mouseMoveEvent(QMouseEvent* e) override;
    void focusOutEvent(QFocusEvent* e) override;

private:
    void send_pointer(QMouseEvent* e, bool down);

    MainWindow* owner_;
    QOpenGLContext* context_ = nullptr;
    bool gl_ready_ = false;
    int region_ = 0;
};

// Segunda ventana con la pantalla inferior (la táctil). Comparte el contexto de la principal.
class BottomScreenWindow : public QWindow {
    Q_OBJECT
public:
    BottomScreenWindow(MainWindow* owner, RenderWindow* main);
    ~BottomScreenWindow() override;
    void present(const QString& capture_path = QString());
    // Imagen del juego (sin bandas negras ni avisos) a ese tamaño, RGBA de arriba abajo.
    bool render_game_image(int width, int height, std::vector<uint8_t>& rgba);

signals:
    void closed();

protected:
    bool event(QEvent* e) override;
    void exposeEvent(QExposeEvent* e) override;
    void resizeEvent(QResizeEvent* e) override;
    void keyPressEvent(QKeyEvent* e) override;
    void keyReleaseEvent(QKeyEvent* e) override;
    void mousePressEvent(QMouseEvent* e) override;
    void mouseReleaseEvent(QMouseEvent* e) override;
    void mouseMoveEvent(QMouseEvent* e) override;
    void mouseDoubleClickEvent(QMouseEvent* e) override;

private:
    bool ensure_gl();
    void send_pointer(QMouseEvent* e, bool down);

    MainWindow* owner_;
    RenderWindow* main_;
    QOpenGLContext* context_ = nullptr;
    unsigned vao_ = 0;
};
