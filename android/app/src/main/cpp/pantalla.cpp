#include "pantalla.h"

#include <android/log.h>

#include <algorithm>
#include <string>

#define ERR(...) __android_log_print(ANDROID_LOG_ERROR, "larpds", __VA_ARGS__)

namespace {

const char* kVS = R"(#version 300 es
uniform vec4 uRect;   // x0, y0, x1, y1 en coordenadas de recorte
uniform vec4 uArea;   // el trozo de la imagen: x0, y0, x1, y1
out vec2 vPos;
void main() {
    vec2 c = vec2(float(gl_VertexID & 1), float(gl_VertexID >> 1));
    vPos = mix(uArea.xy, uArea.zw, c);
    gl_Position = vec4(mix(uRect.xy, uRect.zw, c), 0.0, 1.0);
}
)";

const char* kFSCommon = R"(#version 300 es
precision highp float;
uniform sampler2D uTex;
uniform vec4 uArea;
uniform vec2 uSize;     // toda la imagen, en píxeles de la consola
uniform float uScale, uRes;
uniform bool uHw;
in vec2 vPos;
out vec4 oColor;
vec3 T(vec2 p) {
    float e = 0.5 / uRes;
    p = vec2(clamp(p.x, uArea.x + e, uArea.z - e), clamp(p.y, uArea.y + e, uArea.w - e)); // que no se cuele la otra pantalla
    p /= uSize;
    return uHw ? texture(uTex, vec2(p.x, 1.0 - p.y)).rgb : texture(uTex, p).bgr;
}
vec3 N(vec2 p) { return T(floor(p) + 0.5); }
)";
const char* kFSMain = "void main() { oColor = vec4(filtro(vPos), 1.0); }\n";

const char* kBackgroundFS = R"(#version 300 es
precision highp float;
uniform sampler2D uTex;
in vec2 vPos;
out vec4 oColor;
void main() { oColor = vec4(texture(uTex, vPos).rgb, 1.0); }
)";

GLuint shader(GLenum type, const std::string& src) {
    GLuint s = glCreateShader(type);
    const char* text = src.c_str();
    glShaderSource(s, 1, &text, nullptr);
    glCompileShader(s);
    GLint ok = 0;
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[512] = "";
        glGetShaderInfoLog(s, sizeof log, nullptr, log);
        ERR("Shader: %s", log);
    }
    return s;
}

GLuint link(const std::string& fragment) {
    GLuint p = glCreateProgram();
    GLuint vs = shader(GL_VERTEX_SHADER, kVS), fs = shader(GL_FRAGMENT_SHADER, fragment);
    glAttachShader(p, vs);
    glAttachShader(p, fs);
    glLinkProgram(p);
    glDeleteShader(vs);
    glDeleteShader(fs);
    return p;
}

GLuint new_texture(int w, int h) {
    GLuint t = 0;
    glGenTextures(1, &t);
    glBindTexture(GL_TEXTURE_2D, t);
    glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA8, w, h);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    return t;
}

bool new_framebuffer(GLuint& fbo, GLuint& texture, int w, int h) {
    glActiveTexture(GL_TEXTURE0);
    texture = new_texture(w, h);
    glGenFramebuffers(1, &fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, texture, 0);
    return glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
}

} // namespace

bool Screen::init() {
    if (context_ != EGL_NO_CONTEXT) return true;
    display_ = eglGetDisplay(EGL_DEFAULT_DISPLAY);
    if (!eglInitialize(display_, nullptr, nullptr)) return false;
    const EGLint attrs[] = {EGL_RENDERABLE_TYPE, EGL_OPENGL_ES3_BIT, EGL_SURFACE_TYPE, EGL_WINDOW_BIT | EGL_PBUFFER_BIT,
                            EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_NONE};
    EGLint n = 0;
    if (!eglChooseConfig(display_, attrs, &config_, 1, &n) || n == 0) return false;
    const EGLint ctx[] = {EGL_CONTEXT_CLIENT_VERSION, 3, EGL_NONE}; // Android da la versión 3.x más alta que tenga
    context_ = eglCreateContext(display_, config_, EGL_NO_CONTEXT, ctx);
    if (context_ == EGL_NO_CONTEXT) return false;
    const EGLint tiny[] = {EGL_WIDTH, 1, EGL_HEIGHT, 1, EGL_NONE};
    offscreen_ = eglCreatePbufferSurface(display_, config_, tiny);
    if (!eglMakeCurrent(display_, offscreen_, offscreen_, context_)) { shutdown(); return false; }
    GLint major = 0, minor = 0;
    glGetIntegerv(GL_MAJOR_VERSION, &major);
    glGetIntegerv(GL_MINOR_VERSION, &minor);
    version_ = major * 10 + minor;
    __android_log_print(ANDROID_LOG_INFO, "larpds", "Gráfica: %s, OpenGL ES %d.%d",
                        reinterpret_cast<const char*>(glGetString(GL_RENDERER)), major, minor);
    glGenVertexArrays(1, &vao_);
    texture_ = new_texture(format.w, format.h);
    return true;
}

void Screen::shutdown() {
    set_window(nullptr);
    if (context_ == EGL_NO_CONTEXT) return;
    eglMakeCurrent(display_, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
    if (offscreen_ != EGL_NO_SURFACE) eglDestroySurface(display_, offscreen_);
    eglDestroyContext(display_, context_); // con él se van texturas y programas
    offscreen_ = EGL_NO_SURFACE;
    context_ = EGL_NO_CONTEXT;
    eglReleaseThread();
}

void Screen::set_window(ANativeWindow* window) {
    if (surface_ != EGL_NO_SURFACE) {
        eglMakeCurrent(display_, offscreen_, offscreen_, context_);
        eglDestroySurface(display_, surface_);
        surface_ = EGL_NO_SURFACE;
    }
    if (window_) ANativeWindow_release(window_);
    window_ = window;
    if (!window) return;
    if (!init()) { ERR("No se pudo iniciar OpenGL ES 3 (0x%x)", eglGetError()); return; }
    surface_ = eglCreateWindowSurface(display_, config_, window, nullptr);
    if (surface_ == EGL_NO_SURFACE || !eglMakeCurrent(display_, surface_, surface_, context_)) {
        ERR("No se pudo crear la imagen (0x%x)", eglGetError());
        return;
    }
    eglSwapInterval(display_, 0); // el ritmo lo marca el reloj de la DS, no la pantalla
}

void Screen::upload(const void* pixels) {
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, texture_);
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, format.w, format.h, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
}

GLuint Screen::hw_framebuffer(int scale) {
    if (scale == hw_scale_) return hw_fbo_;
    if (hw_fbo_) { glDeleteFramebuffers(1, &hw_fbo_); glDeleteTextures(1, &hw_texture_); }
    hw_fbo_ = hw_texture_ = 0;
    hw_scale_ = scale;
    if (scale > 0 && !new_framebuffer(hw_fbo_, hw_texture_, format.w * scale, format.h * scale))
        ERR("No se pudo crear la imagen a %dx", scale);
    return hw_fbo_;
}

GLuint Screen::program(int filter) {
    if (!programs_[filter]) programs_[filter] = link(std::string(kFSCommon) + kFilters[filter] + kFSMain);
    return programs_[filter];
}

// El núcleo deja OpenGL a su manera después de cada imagen.
void Screen::reset_state() {
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_STENCIL_TEST);
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_CULL_FACE);
    glDisable(GL_BLEND);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glActiveTexture(GL_TEXTURE0);
    glBindVertexArray(vao_);
}

void Screen::draw(const Rect& top, const Rect& bottom, int filter) {
    EGLint w = 0, h = 0;
    eglQuerySurface(display_, surface_, EGL_WIDTH, &w);
    eglQuerySurface(display_, surface_, EGL_HEIGHT, &h);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    reset_state();
    glViewport(0, 0, w, h);
    glClearColor(0, 0, 0, 1);
    glClear(GL_COLOR_BUFFER_BIT);

    if (background_w_ > 0 && w > 0 && h > 0) { // llena la ventana recortando lo que sobre
        if (!background_program_) background_program_ = link(kBackgroundFS);
        glUseProgram(background_program_);
        glBindTexture(GL_TEXTURE_2D, background_);
        float window = float(w) / h, image = float(background_w_) / background_h_;
        float cx = std::min(1.0f, window / image) / 2, cy = std::min(1.0f, image / window) / 2;
        glUniform4f(glGetUniformLocation(background_program_, "uRect"), -1, 1, 1, -1);
        glUniform4f(glGetUniformLocation(background_program_, "uArea"), 0.5f - cx, 0.5f - cy, 0.5f + cx, 0.5f + cy);
        glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    }

    GLuint p = program(std::clamp(filter, 0, kFilterCount - 1));
    const float res = hw() ? float(hw_scale_) : 1.0f;
    glUseProgram(p);
    glBindTexture(GL_TEXTURE_2D, hw() ? hw_texture_ : texture_);
    glUniform1f(glGetUniformLocation(p, "uRes"), res);
    glUniform1i(glGetUniformLocation(p, "uHw"), hw());
    glUniform2f(glGetUniformLocation(p, "uSize"), float(format.w), float(format.h));
    auto quad = [&](const Rect& r, int x, int y, int cw, int ch) { // `x, y, cw, ch`: el trozo de la imagen
        if (r.w <= 0) return;
        glUniform4f(glGetUniformLocation(p, "uRect"), 2 * r.x / w - 1, 1 - 2 * r.y / h,
                    2 * (r.x + r.w) / w - 1, 1 - 2 * (r.y + r.h) / h);
        glUniform4f(glGetUniformLocation(p, "uArea"), float(x), float(y), float(x + cw), float(y + ch));
        glUniform1f(glGetUniformLocation(p, "uScale"), r.w / (float(cw) * res));
        glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    };
    quad(top, 0, 0, format.w, format.split);
    quad(bottom, format.bottom_x, format.split, format.bottom_w, format.h - format.split);
    glBindVertexArray(0);
    eglSwapBuffers(display_, surface_);
}

void Screen::set_background(const uint32_t* rgba, int w, int h) {
    if (!init()) return;
    if (background_) glDeleteTextures(1, &background_);
    background_ = 0;
    background_w_ = w;
    background_h_ = h;
    if (w <= 0) return;
    glActiveTexture(GL_TEXTURE0);
    background_ = new_texture(w, h);
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
}

std::vector<uint32_t> Screen::capture() {
    const int w = format.w, h = format.h;
    std::vector<uint32_t> raw(size_t(w) * h), out(raw.size());
    if (!small_fbo_) new_framebuffer(small_fbo_, small_texture_, w, h);
    reset_state();
    glBindFramebuffer(GL_READ_FRAMEBUFFER, hw_fbo_);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, small_fbo_);
    glBlitFramebuffer(0, 0, w * hw_scale_, h * hw_scale_, 0, 0, w, h, GL_COLOR_BUFFER_BIT, GL_LINEAR);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, small_fbo_);
    glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
    glPixelStorei(GL_PACK_ROW_LENGTH, 0);
    glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, raw.data());
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            uint32_t c = raw[size_t(h - 1 - y) * w + x]; // 0xAABBGGRR
            out[size_t(y) * w + x] = 0xFF000000 | (c & 0xFF00) | (c >> 16 & 0xFF) | (c & 0xFF) << 16;
        }
    return out;
}
