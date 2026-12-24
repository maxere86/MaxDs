// Dibuja las dos pantallas de la consola en la ventana de Android con OpenGL ES 3.
#pragma once

#include <EGL/egl.h>
#include <GLES3/gl3.h>
#include <android/native_window.h>

#include <cstdint>
#include <vector>

#include "filtros.h"

struct Rect { float x = 0, y = 0, w = 0, h = 0; }; // píxeles de la ventana; w = 0: no se ve

// Cómo vienen las dos pantallas en la imagen que da el núcleo: la de arriba ocupa las filas 0..split.
struct Format { int w, h, split, bottom_x, bottom_w; };
constexpr Format kFormatDS{256, 384, 192, 0, 256}, kFormat3DS{400, 480, 240, 40, 320};

class Screen {
public:
    Format format = kFormatDS; // se elige antes de init()

    // Todo se llama desde el hilo de emulación. El contexto existe aunque no haya ventana.
    bool init();
    void shutdown();
    // Se queda con la referencia de `window`. Con nullptr se suelta la ventana anterior.
    void set_window(ANativeWindow* window);
    bool ready() const { return surface_ != EGL_NO_SURFACE; }
    int gles_version() const { return version_; } // 32 = OpenGL ES 3.2

    // Imagen de 256x384 (arriba la pantalla superior), XRGB8888, hecha por el procesador…
    void upload(const void* pixels);
    // …o dibujada por la gráfica en este framebuffer, `scale` veces más grande y con el origen abajo.
    GLuint hw_framebuffer(int scale);
    bool hw() const { return hw_scale_ > 0; }

    void draw(const Rect& top, const Rect& bottom, int filter);
    void set_background(const uint32_t* rgba, int w, int h); // w = 0: sin fondo
    std::vector<uint32_t> capture(); // la imagen de la gráfica a su tamaño original, en 0xAARRGGBB

private:
    GLuint program(int filter);
    void reset_state();

    ANativeWindow* window_ = nullptr;
    EGLDisplay display_ = EGL_NO_DISPLAY;
    EGLContext context_ = EGL_NO_CONTEXT;
    EGLSurface surface_ = EGL_NO_SURFACE, offscreen_ = EGL_NO_SURFACE;
    EGLConfig config_ = nullptr;
    int version_ = 0;
    GLuint programs_[kFilterCount]{};
    GLuint background_program_ = 0, background_ = 0, vao_ = 0;
    int background_w_ = 0, background_h_ = 0;
    GLuint texture_ = 0;
    GLuint hw_fbo_ = 0, hw_texture_ = 0, small_fbo_ = 0, small_texture_ = 0;
    int hw_scale_ = 0;
};
