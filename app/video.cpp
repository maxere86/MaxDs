#include "video.h"

#include <SDL_opengl.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>

// Funciones de OpenGL posteriores a la 1.1: en Windows hay que pedirlas al driver.
namespace gl {
PFNGLCREATESHADERPROC CreateShader;
PFNGLSHADERSOURCEPROC ShaderSource;
PFNGLCOMPILESHADERPROC CompileShader;
PFNGLGETSHADERIVPROC GetShaderiv;
PFNGLGETSHADERINFOLOGPROC GetShaderInfoLog;
PFNGLDELETESHADERPROC DeleteShader;
PFNGLCREATEPROGRAMPROC CreateProgram;
PFNGLATTACHSHADERPROC AttachShader;
PFNGLLINKPROGRAMPROC LinkProgram;
PFNGLGETPROGRAMIVPROC GetProgramiv;
PFNGLGETPROGRAMINFOLOGPROC GetProgramInfoLog;
PFNGLDELETEPROGRAMPROC DeleteProgram;
PFNGLUSEPROGRAMPROC UseProgram;
PFNGLGETUNIFORMLOCATIONPROC GetUniformLocation;
PFNGLUNIFORM1IPROC Uniform1i;
PFNGLUNIFORM1FPROC Uniform1f;
PFNGLUNIFORM2FPROC Uniform2f;
PFNGLGENVERTEXARRAYSPROC GenVertexArrays;
PFNGLBINDVERTEXARRAYPROC BindVertexArray;
PFNGLDELETEVERTEXARRAYSPROC DeleteVertexArrays;
PFNGLACTIVETEXTUREPROC ActiveTexture;
PFNGLBINDBUFFERPROC BindBuffer;
PFNGLBINDSAMPLERPROC BindSampler;
PFNGLGENFRAMEBUFFERSPROC GenFramebuffers;
PFNGLBINDFRAMEBUFFERPROC BindFramebuffer;
PFNGLFRAMEBUFFERTEXTURE2DPROC FramebufferTexture2D;
PFNGLCHECKFRAMEBUFFERSTATUSPROC CheckFramebufferStatus;
PFNGLDELETEFRAMEBUFFERSPROC DeleteFramebuffers;
PFNGLGENRENDERBUFFERSPROC GenRenderbuffers;
PFNGLBINDRENDERBUFFERPROC BindRenderbuffer;
PFNGLRENDERBUFFERSTORAGEPROC RenderbufferStorage;
PFNGLFRAMEBUFFERRENDERBUFFERPROC FramebufferRenderbuffer;
PFNGLDELETERENDERBUFFERSPROC DeleteRenderbuffers;

bool load(Video::ProcLoader loader, std::string& error) {
#define LOAD(name)                                                                      \
    name = reinterpret_cast<decltype(name)>(loader("gl" #name));                        \
    if (!name) { error = "falta la función OpenGL gl" #name; return false; }
    LOAD(CreateShader) LOAD(ShaderSource) LOAD(CompileShader) LOAD(GetShaderiv)
    LOAD(GetShaderInfoLog) LOAD(DeleteShader) LOAD(CreateProgram) LOAD(AttachShader)
    LOAD(LinkProgram) LOAD(GetProgramiv) LOAD(GetProgramInfoLog) LOAD(DeleteProgram)
    LOAD(UseProgram) LOAD(GetUniformLocation) LOAD(Uniform1i) LOAD(Uniform1f) LOAD(Uniform2f)
    LOAD(GenVertexArrays) LOAD(BindVertexArray) LOAD(DeleteVertexArrays) LOAD(ActiveTexture)
    LOAD(BindBuffer) LOAD(BindSampler)
    LOAD(GenFramebuffers) LOAD(BindFramebuffer) LOAD(FramebufferTexture2D)
    LOAD(CheckFramebufferStatus) LOAD(DeleteFramebuffers) LOAD(GenRenderbuffers)
    LOAD(BindRenderbuffer) LOAD(RenderbufferStorage) LOAD(FramebufferRenderbuffer)
    LOAD(DeleteRenderbuffers)
#undef LOAD
    return true;
}
} // namespace gl

namespace {

// Dibuja un rectángulo que ocupa todo el viewport, sin buffers de vértices.
const char* kVertexShader = R"(#version 330 core
uniform vec2 uTexScale;
uniform vec2 uTexOffset;  // esquina de la parte de la textura que se dibuja
uniform float uFlipY;   // 0: fila 0 = arriba (software)   1: fila 0 = abajo (OpenGL)
out vec2 vUV;
void main() {
    vec2 pos = vec2((gl_VertexID & 1) == 0 ? -1.0 : 1.0,
                    (gl_VertexID & 2) == 0 ? -1.0 : 1.0);
    gl_Position = vec4(pos, 0.0, 1.0);
    float v = mix(0.5 - pos.y * 0.5, 0.5 + pos.y * 0.5, uFlipY);
    vUV = uTexOffset + vec2(pos.x * 0.5 + 0.5, v) * uTexScale;
}
)";

const char* kFragmentShader = R"(#version 330 core
in vec2 vUV;
uniform sampler2D uTex;
uniform int uFilter;      // ver Video::Filter
uniform vec2 uTexSize;    // tamaño de la textura en texels
uniform vec2 uScale;      // píxeles de pantalla por texel
uniform float uNative;    // texels por píxel de la consola
out vec4 oColor;

// Píxeles nítidos: cada píxel se agranda como un bloque y solo se suaviza el borde,
// para que todos midan lo mismo aunque la escala no sea entera.
vec3 sharp(vec2 uv) {
    vec2 t = uv * uTexSize;
    vec2 i = floor(t);
    vec2 d = (t - i) - 0.5;                       // distancia al centro del texel
    vec2 s = max(uScale, vec2(1.0));
    vec2 inside = 0.5 - 0.5 / s;                  // zona que se pinta del color exacto
    vec2 f = (d - clamp(d, -inside, inside)) * s + 0.5;
    return texture(uTex, (i + f) / uTexSize).rgb;
}

void main() {
    vec3 c;
    if (uFilter == 1)      c = texture(uTex, vUV).rgb;
    else if (uFilter == 2) c = texelFetch(uTex, ivec2(floor(vUV * uTexSize)), 0).rgb;
    else                   c = sharp(vUV);

    // Para las líneas y la rejilla se oscurece la parte final de cada píxel de la consola.
    // El ancho de esa franja es de al menos un píxel de pantalla, para que se vea a cualquier tamaño.
    vec2 cells = uTexSize / uNative;              // píxeles de la consola en la textura
    vec2 p = fract(vUV * cells);
    vec2 px = max(uScale * uNative, vec2(1.0));   // píxeles de pantalla por píxel de consola
    vec2 band = clamp(vec2(1.0) / px, vec2(0.0), vec2(0.5)) * 1.0;
    if (uFilter == 3) {        // líneas de TV
        float dark = smoothstep(1.0 - band.y * 1.6, 1.0 - band.y * 0.4, p.y);
        c *= mix(1.0, 0.45, dark) * 1.08;
    } else if (uFilter == 4) { // rejilla LCD
        vec2 dark = smoothstep(vec2(1.0) - band * 1.4, vec2(1.0) - band * 0.4, p);
        c *= mix(1.0, 0.68, max(dark.x, dark.y)) * 1.06;
    }
    oColor = vec4(min(c, vec3(1.0)), 1.0);
}
)";

GLuint compile(GLenum type, const char* src, std::string& error) {
    GLuint s = gl::CreateShader(type);
    gl::ShaderSource(s, 1, &src, nullptr);
    gl::CompileShader(s);
    GLint ok = 0;
    gl::GetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[1024] = {};
        gl::GetShaderInfoLog(s, sizeof(log), nullptr, log);
        error = std::string("error compilando shader: ") + log;
        gl::DeleteShader(s);
        return 0;
    }
    return s;
}

void set_texture_params() {
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
}

} // namespace

bool Video::init(ProcLoader loader, std::string& error) {
    GLint major = 0, minor = 0;
    glGetIntegerv(GL_MAJOR_VERSION, &major);
    glGetIntegerv(GL_MINOR_VERSION, &minor);
    gl_major_ = major;
    gl_minor_ = minor;

    if (!gl::load(loader, error)) return false;

    GLuint vs = compile(GL_VERTEX_SHADER, kVertexShader, error);
    if (!vs) return false;
    GLuint fs = compile(GL_FRAGMENT_SHADER, kFragmentShader, error);
    if (!fs) return false;
    program_ = gl::CreateProgram();
    gl::AttachShader(program_, vs);
    gl::AttachShader(program_, fs);
    gl::LinkProgram(program_);
    gl::DeleteShader(vs);
    gl::DeleteShader(fs);
    GLint ok = 0;
    gl::GetProgramiv(program_, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[1024] = {};
        gl::GetProgramInfoLog(program_, sizeof(log), nullptr, log);
        error = std::string("error enlazando shaders: ") + log;
        return false;
    }
    gl::UseProgram(program_);
    gl::Uniform1i(gl::GetUniformLocation(program_, "uTex"), 0);
    u_tex_scale_ = gl::GetUniformLocation(program_, "uTexScale");
    u_tex_offset_ = gl::GetUniformLocation(program_, "uTexOffset");
    u_flip_y_ = gl::GetUniformLocation(program_, "uFlipY");
    u_filter_ = gl::GetUniformLocation(program_, "uFilter");
    u_tex_size_ = gl::GetUniformLocation(program_, "uTexSize");
    u_scale_ = gl::GetUniformLocation(program_, "uScale");
    u_native_ = gl::GetUniformLocation(program_, "uNative");

    GLuint vao = 0;
    gl::GenVertexArrays(1, &vao); // el perfil core exige un VAO aunque no tenga datos
    vao_ = vao;

    GLuint tex = 0;
    glGenTextures(1, &tex);
    texture_ = tex;

    unbind_all();
    std::printf("OpenGL %d.%d: %s | %s\n", gl_major_, gl_minor_,
                reinterpret_cast<const char*>(glGetString(GL_VERSION)),
                reinterpret_cast<const char*>(glGetString(GL_RENDERER)));
    return true;
}

void Video::shutdown() {
    if (program_) {
        GLuint ids[3] = {texture_, fbo_texture_, overlay_tex_};
        glDeleteTextures(3, ids);
        GLuint vao = vao_, fbo = fbo_, rb = fbo_depth_;
        if (vao) gl::DeleteVertexArrays(1, &vao);
        if (fbo) gl::DeleteFramebuffers(1, &fbo);
        if (rb) gl::DeleteRenderbuffers(1, &rb);
        if (program_) gl::DeleteProgram(program_);
        program_ = vao_ = texture_ = fbo_ = fbo_texture_ = fbo_depth_ = overlay_tex_ = 0;
    }
}

void Video::set_geometry(const retro_game_geometry& geometry) {
    geometry_ = geometry;
    if (!fbo_) { // en modo GPU no hace falta textura de software
        ensure_texture(std::max(geometry.max_width, geometry.base_width),
                       std::max(geometry.max_height, geometry.base_height));
    }
}

void Video::ensure_texture(unsigned width, unsigned height) {
    if (width <= tex_w_ && height <= tex_h_) return;
    tex_w_ = std::max(width, tex_w_);
    tex_h_ = std::max(height, tex_h_);
    glBindTexture(GL_TEXTURE_2D, texture_);
    set_texture_params();
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, tex_w_, tex_h_, 0, GL_BGRA, GL_UNSIGNED_BYTE, nullptr);
}

void Video::upload_frame(const void* data, unsigned width, unsigned height, size_t pitch,
                         retro_pixel_format format) {
    ensure_texture(width, height);

    GLenum gl_format = GL_BGRA, gl_type = GL_UNSIGNED_INT_8_8_8_8_REV;
    unsigned bpp = 4;
    switch (format) {
    case RETRO_PIXEL_FORMAT_XRGB8888: gl_format = GL_BGRA; gl_type = GL_UNSIGNED_INT_8_8_8_8_REV; bpp = 4; break;
    case RETRO_PIXEL_FORMAT_RGB565:   gl_format = GL_RGB;  gl_type = GL_UNSIGNED_SHORT_5_6_5;       bpp = 2; break;
    case RETRO_PIXEL_FORMAT_0RGB1555: gl_format = GL_BGRA; gl_type = GL_UNSIGNED_SHORT_1_5_5_5_REV; bpp = 2; break;
    default: return;
    }

    gl::BindBuffer(GL_PIXEL_UNPACK_BUFFER, 0); // por si el núcleo dejó uno enlazado
    glBindTexture(GL_TEXTURE_2D, texture_);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glPixelStorei(GL_UNPACK_ROW_LENGTH, static_cast<GLint>(pitch / bpp));
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, width, height, gl_format, gl_type, data);
    unbind_all();

    frame_w_ = width;
    frame_h_ = height;
    using_hw_frame_ = false;
    has_frame_ = true;
}

bool Video::create_hw_framebuffer(unsigned width, unsigned height, bool depth, bool stencil,
                                  bool bottom_left_origin, std::string& error) {
    fbo_bottom_left_ = bottom_left_origin;
    fbo_w_ = width;
    fbo_h_ = height;

    if (!fbo_texture_) {
        GLuint tex = 0;
        glGenTextures(1, &tex);
        fbo_texture_ = tex;
    }
    glBindTexture(GL_TEXTURE_2D, fbo_texture_);
    set_texture_params();
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);

    if (!fbo_) {
        GLuint fbo = 0;
        gl::GenFramebuffers(1, &fbo);
        fbo_ = fbo;
    }
    gl::BindFramebuffer(GL_FRAMEBUFFER, fbo_);
    gl::FramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, fbo_texture_, 0);

    if (depth || stencil) {
        if (!fbo_depth_) {
            GLuint rb = 0;
            gl::GenRenderbuffers(1, &rb);
            fbo_depth_ = rb;
        }
        gl::BindRenderbuffer(GL_RENDERBUFFER, fbo_depth_);
        gl::RenderbufferStorage(GL_RENDERBUFFER, stencil ? GL_DEPTH24_STENCIL8 : GL_DEPTH_COMPONENT24,
                                width, height);
        gl::FramebufferRenderbuffer(GL_FRAMEBUFFER,
                                    stencil ? GL_DEPTH_STENCIL_ATTACHMENT : GL_DEPTH_ATTACHMENT,
                                    GL_RENDERBUFFER, fbo_depth_);
        gl::BindRenderbuffer(GL_RENDERBUFFER, 0);
    }

    GLenum status = gl::CheckFramebufferStatus(GL_FRAMEBUFFER);
    glClearColor(0, 0, 0, 1);
    glClear(GL_COLOR_BUFFER_BIT);
    unbind_all();
    if (status != GL_FRAMEBUFFER_COMPLETE) {
        char buf[64];
        std::snprintf(buf, sizeof(buf), "framebuffer incompleto (0x%X)", status);
        error = buf;
        return false;
    }
    std::printf("Framebuffer GPU: %ux%u%s%s\n", width, height, depth ? " +profundidad" : "",
                stencil ? " +stencil" : "");
    return true;
}

void Video::release_hw_framebuffer() {
    GLuint fbo = fbo_, tex = fbo_texture_, rb = fbo_depth_;
    if (fbo) gl::DeleteFramebuffers(1, &fbo);
    if (tex) glDeleteTextures(1, &tex);
    if (rb) gl::DeleteRenderbuffers(1, &rb);
    fbo_ = fbo_texture_ = fbo_depth_ = 0;
    fbo_w_ = fbo_h_ = 0;
    using_hw_frame_ = false;
    unbind_all();
}

void Video::present_hw_frame(unsigned width, unsigned height) {
    ext_tex_ = 0;
    frame_w_ = std::min(width, fbo_w_);
    frame_h_ = std::min(height, fbo_h_);
    using_hw_frame_ = true;
    has_frame_ = true;
}

void Video::present_external_frame(unsigned texture, unsigned tex_w, unsigned tex_h, unsigned width, unsigned height) {
    ext_tex_ = texture;
    ext_w_ = tex_w;
    ext_h_ = tex_h;
    frame_w_ = std::min(width, tex_w);
    frame_h_ = std::min(height, tex_h);
    using_hw_frame_ = true;
    has_frame_ = texture != 0;
}

void Video::unbind_all() {
    // Dejar OpenGL como recién creado: los núcleos con GPU (Azahar) guardan una copia de lo que
    // creen que está enlazado y no lo vuelven a enlazar si coincide. Si dejáramos nuestro shader,
    // VAO o textura activos, el núcleo acabaría dibujando con ellos.
    gl::UseProgram(0);
    gl::BindVertexArray(0);
    gl::ActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, 0);
    gl::BindSampler(0, 0);
    gl::BindFramebuffer(GL_FRAMEBUFFER, 0);
    gl::BindRenderbuffer(GL_RENDERBUFFER, 0);
    gl::BindBuffer(GL_ARRAY_BUFFER, 0);
    gl::BindBuffer(GL_PIXEL_PACK_BUFFER, 0);
    gl::BindBuffer(GL_PIXEL_UNPACK_BUFFER, 0);
    gl::BindBuffer(GL_UNIFORM_BUFFER, 0);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    glPixelStorei(GL_PACK_ALIGNMENT, 4);
    glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
}

void Video::reset_gl_state(unsigned target_fbo) {
    // El núcleo comparte nuestro contexto y puede dejar cualquier estado activado.
    gl::BindFramebuffer(GL_FRAMEBUFFER, target_fbo);
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_STENCIL_TEST);
    glDisable(GL_BLEND);
    glDisable(GL_CULL_FACE);
    glDisable(GL_FRAMEBUFFER_SRGB);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    gl::UseProgram(program_);
    gl::BindVertexArray(vao_);
    gl::ActiveTexture(GL_TEXTURE0);
    gl::BindSampler(0, 0);
}

unsigned Video::create_vao() {
    GLuint vao = 0;
    gl::GenVertexArrays(1, &vao);
    return vao;
}

void Video::delete_vao(unsigned vao) {
    GLuint v = vao;
    if (v) gl::DeleteVertexArrays(1, &v);
}

void Video::region_rect(int region, float& x, float& y, float& w, float& h) const {
    float fw = float(frame_w_), fh = float(frame_h_);
    x = 0; y = 0; w = fw; h = fh;
    if (region == RegionTop) {
        h = fh / 2;
    } else if (region == RegionBottom) {
        h = fh / 2;
        w = std::min(fw, std::round(h * 4.0f / 3.0f));
        x = std::round((fw - w) / 2);
        y = fh / 2;
    }
}

float Video::region_aspect(int region) const {
    if (frame_w_ == 0 || frame_h_ == 0) return 0.0f;
    if (region == RegionAll)
        return geometry_.aspect_ratio > 0.0f ? geometry_.aspect_ratio : float(frame_w_) / float(frame_h_);
    float x, y, w, h;
    region_rect(region, x, y, w, h);
    return w / h;
}

void Video::draw(int dw, int dh, unsigned target_fbo, int region, unsigned vao) {
    reset_gl_state(target_fbo);
    if (vao) gl::BindVertexArray(vao);

    glViewport(0, 0, dw, dh);
    glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);
    if (!has_frame_ || dw <= 0 || dh <= 0 || frame_w_ == 0 || frame_h_ == 0) { unbind_all(); return; }

    // Mantener la relación de aspecto con bandas negras.
    float rx, ry, rw, rh;
    region_rect(region, rx, ry, rw, rh);
    float aspect = region_aspect(region);
    int vw = dw, vh = dh;
    if (float(dw) / float(dh) > aspect) vw = static_cast<int>(std::lround(dh * aspect));
    else                                vh = static_cast<int>(std::lround(dw / aspect));
    int vx = (dw - vw) / 2, vy = (dh - vh) / 2;
    if (region == RegionAll) {
        viewport_ = {vx, vy, vw, vh}; // centrado: igual en coordenadas de ventana y de OpenGL
        pointer_viewport_ = viewport_;
    } else if (region == RegionBottom) {
        // La pantalla táctil está en esta ventana: dónde quedaría la imagen entera.
        float sx = vw / rw, sy = vh / rh;
        pointer_viewport_ = {int(std::lround(vx - rx * sx)), int(std::lround(vy - ry * sy)),
                             int(std::lround(frame_w_ * sx)), int(std::lround(frame_h_ * sy))};
    }

    glViewport(vx, vy, vw, vh);
    unsigned tw = using_hw_frame_ ? fbo_w_ : tex_w_, th = using_hw_frame_ ? fbo_h_ : tex_h_;
    bool flip = using_hw_frame_ && fbo_bottom_left_;
    GLuint tex = using_hw_frame_ ? fbo_texture_ : texture_;
    if (ext_tex_) { tw = ext_w_; th = ext_h_; flip = false; tex = ext_tex_; }
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR); // el shader decide cómo muestrear
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    gl::Uniform2f(u_tex_scale_, rw / float(tw), rh / float(th));
    gl::Uniform2f(u_tex_offset_, rx / float(tw), (flip ? float(frame_h_) - ry - rh : ry) / float(th));
    gl::Uniform1f(u_flip_y_, flip ? 1.0f : 0.0f);
    gl::Uniform1i(u_filter_, filter_);
    gl::Uniform2f(u_tex_size_, float(tw), float(th));
    gl::Uniform2f(u_scale_, float(vw) / rw, float(vh) / rh);
    gl::Uniform1f(u_native_, using_hw_frame_ ? float(native_scale_) : 1.0f);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    if (region != RegionBottom && has_overlay_ && overlay_w_ > 0 && overlay_h_ > 0) {
        const int margin = 12;
        if (overlay_centered_) glViewport((dw - overlay_w_) / 2, (dh - overlay_h_) / 2, overlay_w_, overlay_h_);
        else glViewport(margin, dh - margin - overlay_h_, overlay_w_, overlay_h_); // tamaño real, sin escalar
        glBindTexture(GL_TEXTURE_2D, overlay_tex_);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        gl::Uniform2f(u_tex_scale_, 1.0f, 1.0f);
        gl::Uniform2f(u_tex_offset_, 0.0f, 0.0f);
        gl::Uniform1f(u_flip_y_, 0.0f);
        gl::Uniform1i(u_filter_, FilterNearest);
        gl::Uniform2f(u_tex_size_, float(overlay_w_), float(overlay_h_));
        glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    }
    unbind_all();
}

void Video::set_overlay(const uint32_t* pixels, int width, int height) {
    if (!pixels || width <= 0 || height <= 0) { has_overlay_ = false; return; }
    if (!overlay_tex_) {
        GLuint tex = 0;
        glGenTextures(1, &tex);
        overlay_tex_ = tex;
    }
    gl::BindBuffer(GL_PIXEL_UNPACK_BUFFER, 0);
    glBindTexture(GL_TEXTURE_2D, overlay_tex_);
    set_texture_params();
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, width, height, 0, GL_BGRA, GL_UNSIGNED_INT_8_8_8_8_REV, pixels);
    unbind_all();
    overlay_w_ = width;
    overlay_h_ = height;
    has_overlay_ = true;
}

void Video::draw_offscreen(int width, int height, unsigned target_fbo) {
    ViewRect keep_view = viewport_, keep_pointer = pointer_viewport_;
    bool keep_overlay = has_overlay_;
    has_overlay_ = false;
    draw(width, height, target_fbo, RegionAll);
    has_overlay_ = keep_overlay;
    viewport_ = keep_view;
    pointer_viewport_ = keep_pointer;
}

void Video::game_size(int& width, int& height) const {
    width = height = 0;
    if (!has_frame_ || frame_w_ == 0 || frame_h_ == 0) return;
    float aspect = region_aspect(RegionAll);
    height = int(frame_h_);
    width = aspect > 0 ? int(std::lround(height * aspect)) : int(frame_w_);
}

bool Video::capture_game(int width, int height, std::vector<uint8_t>& rgba) {
    if (width <= 0 || height <= 0 || !has_frame_) return false;
    if (!cap_fbo_) {
        GLuint fbo = 0, tex = 0;
        gl::GenFramebuffers(1, &fbo);
        glGenTextures(1, &tex);
        cap_fbo_ = fbo;
        cap_tex_ = tex;
    }
    if (cap_w_ != width || cap_h_ != height) {
        glBindTexture(GL_TEXTURE_2D, cap_tex_);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        gl::BindFramebuffer(GL_FRAMEBUFFER, cap_fbo_);
        gl::FramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, cap_tex_, 0);
        glBindTexture(GL_TEXTURE_2D, 0);
        cap_w_ = width;
        cap_h_ = height;
    }
    draw_offscreen(width, height, cap_fbo_);
    gl::BindFramebuffer(GL_FRAMEBUFFER, cap_fbo_);
    bool ok = read_pixels(width, height, rgba);
    gl::BindFramebuffer(GL_FRAMEBUFFER, 0);
    return ok;
}

bool Video::read_pixels(int dw, int dh, std::vector<uint8_t>& rgba) {
    if (dw <= 0 || dh <= 0) return false;
    std::vector<uint8_t> pixels(size_t(dw) * dh * 4);
    rgba.resize(pixels.size());
    gl::BindBuffer(GL_PIXEL_PACK_BUFFER, 0);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadPixels(0, 0, dw, dh, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
    glPixelStorei(GL_PACK_ALIGNMENT, 4);
    for (int y = 0; y < dh; ++y) // OpenGL lee de abajo arriba
        std::copy_n(&pixels[size_t(dh - 1 - y) * dw * 4], size_t(dw) * 4, &rgba[size_t(y) * dw * 4]);
    return true;
}