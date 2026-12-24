// Núcleo libretro de Nintendo DS basado en melonDS (GPLv3).
//
// Imagen: las dos pantallas apiladas (arriba la superior), 256x384, XRGB8888.
// Resolución aumentada (opción melonds_resolucion > 1 al abrir el juego): el 3D se dibuja con el
// renderizador OpenGL de melonDS a 2x..5x y la imagen sale por la GPU (libretro HW render).
// Táctil: el puntero/ratón sobre la mitad inferior.
// BIOS: si en <system>/melonDS/ están bios9.bin, bios7.bin y firmware.bin se usan;
//       si no, las BIOS libres de melonDS (FreeBIOS) y un firmware generado.

#include "libretro.h"
#include "melonds_state.h"
#include "lan_mp.h"
#include "local_mp.h"
#include "internet.h"

#include "Args.h"
#include "GPU.h"
#include "NDS.h"
#include "NDSCart.h"
#include "Platform.h"
#include "RTC.h"
#include "SPI_Firmware.h"
#include "SPU.h"
#include "Savestate.h"
#include "DSi.h"
#include "DSi_NAND.h"
#include "GBACart.h"
#include "GPU3D_OpenGL.h"
#include "GPU3D_Soft.h"
#include "PlatformOGL.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <optional>
#include <random>
#include <vector>

#ifdef __ANDROID__
#include <unistd.h>
#endif

using namespace melonDS;
namespace fs = std::filesystem;

MelonState g_melon;

namespace {

constexpr unsigned kScreenW = 256, kScreenH = 192;
constexpr double kFps = 33513982.0 / (6.0 * 355.0 * 263.0); // ~59.8261, la frecuencia real de la DS
constexpr double kSampleRate = 48000.0;

// Android usa OpenGL ES (melonDS con el parche android/melonds-gles.patch, de melonDS Android).
#ifdef __ANDROID__
constexpr int kMaxScale = 8;
#define SHADER_HEADER "#version 300 es\nprecision highp float;\n"
#else
constexpr int kMaxScale = 5;
#define SHADER_HEADER "#version 150\n"
#endif

retro_environment_t env_cb;
retro_video_refresh_t video_cb;
retro_audio_sample_batch_t audio_batch_cb;
retro_input_poll_t input_poll_cb;
retro_input_state_t input_state_cb;

// ---- Disposición de las pantallas
// Imagen de salida más grande posible: pantalla grande (x2) + pequeña al lado = 768 x 384.
constexpr unsigned kMaxW = kScreenW * 3, kMaxH = kScreenH * 2;
uint32_t framebuffer[kMaxW * kMaxH];

enum class Layout { Vertical, Horizontal, Large, Single };
Layout layout = Layout::Vertical;
bool swapped = false;          // la pantalla "principal" es la inferior

struct Placement { int x, y, scale; bool visible; };
struct Arrangement { unsigned w, h; Placement first, second; }; // first = principal

Arrangement arrangement() {
    switch (layout) {
    case Layout::Horizontal: return {kScreenW * 2, kScreenH, {0, 0, 1, true}, {int(kScreenW), 0, 1, true}};
    case Layout::Large:      return {kMaxW, kMaxH, {0, 0, 2, true}, {int(kScreenW * 2), int(kScreenH), 1, true}};
    case Layout::Single:     return {kScreenW, kScreenH, {0, 0, 1, true}, {0, 0, 1, false}};
    default:                 return {kScreenW, kScreenH * 2, {0, 0, 1, true}, {0, int(kScreenH), 1, true}};
    }
}

void blit(const uint32_t* src, const Placement& p, unsigned out_w) {
    for (unsigned y = 0; y < kScreenH * p.scale; ++y) {
        const uint32_t* row = src + (y / p.scale) * kScreenW;
        uint32_t* dst = framebuffer + size_t(p.y + y) * out_w + p.x;
        if (p.scale == 1) std::memcpy(dst, row, kScreenW * 4);
        else for (unsigned x = 0; x < kScreenW * p.scale; ++x) dst[x] = row[x / p.scale];
    }
}

const char* get_variable(const char* key);

// ---- Resolución aumentada (OpenGL)
retro_hw_render_callback hw_render{};
bool gl_mode = false;            // se pidió la GPU al abrir el juego
bool gl_ready = false;           // contexto listo y renderizador OpenGL puesto
int res_scale = 1;               // escala pedida (1..kMaxScale)
GLRenderer* gl_renderer = nullptr;
GLuint gl_program = 0, gl_vao = 0, gl_vbo = 0;

int wanted_scale() {
    int s = std::atoi(get_variable("melonds_resolucion"));
    return std::clamp(s, 1, kMaxScale);
}
int out_scale() { return gl_mode ? res_scale : 1; } // la imagen sale a esta escala

retro_game_geometry current_geometry() {
    Arrangement a = arrangement();
    retro_game_geometry g{};
    int s = out_scale();
    g.base_width = a.w * s;
    g.base_height = a.h * s;
    g.max_width = kMaxW * s;
    g.max_height = kMaxH * s;
    g.aspect_ratio = float(a.w) / float(a.h);
    return g;
}

#ifndef __ANDROID__
// Jugar por Wi-Fi con un móvil u otro PC: "crear<TAB>nombre<TAB>juego" o "unirse<TAB>dirección<TAB>nombre".
// Se hace al abrir el juego, porque el número de jugador cambia la dirección de la consola.
void connect_lan(const std::string& request) {
    const size_t a = request.find('\t'), b = a == std::string::npos ? a : request.find('\t', a + 1);
    if (b == std::string::npos) return;
    const std::string kind = request.substr(0, a), first = request.substr(a + 1, b - a - 1), second = request.substr(b + 1);
    if (kind == "crear") { Lan::create(0, first, second); return; }
    if (!Lan::join(0, first, second)) return;
    for (int i = 0; i < 200 && Lan::joining(); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(20));
    if (Lan::joining()) Lan::leave(); // no contesta
}
#endif

const char* get_variable(const char* key) {
    retro_variable var{key, nullptr};
    return env_cb && env_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value ? var.value : "";
}

// Lee las opciones; devuelve true si cambió la forma de la imagen.
bool read_options() {
    std::string l = get_variable("melonds_layout");
    Layout new_layout = l == "horizontal" ? Layout::Horizontal : l == "grande" ? Layout::Large
                      : l == "una" ? Layout::Single : Layout::Vertical;
    bool new_swapped = std::string(get_variable("melonds_swap")) == "si";
    bool changed = new_layout != layout || new_swapped != swapped;
    layout = new_layout;
    swapped = new_swapped;
    int scale = wanted_scale();
    if (gl_mode && scale != res_scale) {
        res_scale = scale;
        if (gl_renderer) gl_renderer->SetScaleFactor(scale);
        changed = true;
    }
    return changed;
}
int16_t audio_buffer[4096 * 2];



// ---- Cursor táctil con el stick derecho (R3 = tocar). Se ve mientras se usa y 2 s después.
struct StickCursor {
    float x = kScreenW / 2.0f, y = kScreenH / 2.0f;
    int visible_frames = 0;
} stick_cursor;

// Mueve el cursor; devuelve true si R3 está pulsado (tocar donde está).
bool update_stick_cursor() {
    auto axis = [](unsigned id) {
        float v = input_state_cb(0, RETRO_DEVICE_ANALOG, RETRO_DEVICE_INDEX_ANALOG_RIGHT, id) / 32767.0f;
        if (std::fabs(v) < 0.18f) return 0.0f;
        return v * std::fabs(v); // más precisión con poco recorrido
    };
    float dx = axis(RETRO_DEVICE_ID_ANALOG_X), dy = axis(RETRO_DEVICE_ID_ANALOG_Y);
    bool press = input_state_cb(0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_R3) != 0;
    if (dx != 0 || dy != 0 || press) stick_cursor.visible_frames = 120;
    else if (stick_cursor.visible_frames > 0) --stick_cursor.visible_frames;
    constexpr float kSpeed = 6.0f; // píxeles de la DS por fotograma con el stick al máximo
    stick_cursor.x = std::clamp(stick_cursor.x + dx * kSpeed, 0.0f, float(kScreenW - 1));
    stick_cursor.y = std::clamp(stick_cursor.y + dy * kSpeed, 0.0f, float(kScreenH - 1));
    return press;
}

// Dibuja el cursor (una cruz blanca con borde oscuro) sobre la pantalla táctil de la imagen.
void draw_stick_cursor(const struct Placement& p, unsigned out_w) {
    if (stick_cursor.visible_frames <= 0 || !p.visible) return;
    int cx = int(stick_cursor.x), cy = int(stick_cursor.y);
    auto put = [&](int x, int y, uint32_t color) {
        if (x < 0 || y < 0 || x >= int(kScreenW) || y >= int(kScreenH)) return;
        for (int sy = 0; sy < p.scale; ++sy)
            for (int sx = 0; sx < p.scale; ++sx)
                framebuffer[size_t(p.y + y * p.scale + sy) * out_w + p.x + x * p.scale + sx] = color;
    };
    for (int pass = 0; pass < 2; ++pass) {
        uint32_t color = pass == 0 ? 0xFF202020u : 0xFFFFFFFFu;
        int r = pass == 0 ? 1 : 0;
        for (int i = -5; i <= 5; ++i)
            for (int t = -r; t <= r; ++t) {
                if (std::abs(i) < 2) continue; // hueco en el centro para ver dónde se toca
                put(cx + i, cy + t, color);
                put(cx + t, cy + i, color);
            }
    }
    put(cx, cy, 0xFFFFFFFFu);
}

void show_message(const std::string& text) {
    static std::string kept; // el programa puede leerlo después de volver
    kept = text;
    retro_message m{kept.c_str(), 600};
    if (env_cb) env_cb(RETRO_ENVIRONMENT_SET_MESSAGE, &m);
}

void log(retro_log_level level, const char* fmt, const char* arg = "") {
    if (g_melon.log) g_melon.log(level, fmt, arg);
}

std::string dir_from_env(unsigned cmd) {
    const char* dir = nullptr;
    if (env_cb && env_cb(cmd, &dir) && dir) return dir;
    return ".";
}

template <typename Image>
std::unique_ptr<Image> load_bios(const fs::path& path) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return nullptr;
    auto img = std::make_unique<Image>();
    f.read(reinterpret_cast<char*>(img->data()), img->size());
    return f.gcount() == std::streamsize(img->size()) ? std::move(img) : nullptr;
}

std::vector<uint8_t> read_file(const fs::path& path) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return {};
    return std::vector<uint8_t>(std::istreambuf_iterator<char>(f), {});
}

// Modo DSi: necesita los archivos de una DSi propia en system/melonDS (no hay versiones libres):
//   bios9.bin, bios7.bin (los de DS), bios9i.bin, bios7i.bin, dsi_firmware.bin, dsi_nand.bin
// Si falta algo se explica en el registro y se arranca como DS.
std::optional<DSiArgs> make_dsi_args(NDSArgs& base, const fs::path& sys, std::string& problem) {
    auto bios9 = load_bios<ARM9BIOSImage>(sys / "bios9.bin");
    auto bios7 = load_bios<ARM7BIOSImage>(sys / "bios7.bin");
    auto bios9i = load_bios<DSiBIOSImage>(sys / "bios9i.bin");
    auto bios7i = load_bios<DSiBIOSImage>(sys / "bios7i.bin");
    std::string missing;
    if (!bios9) missing += " bios9.bin";
    if (!bios7) missing += " bios7.bin";
    if (!bios9i) missing += " bios9i.bin";
    if (!bios7i) missing += " bios7i.bin";
    std::optional<Firmware> firmware;
    if (Platform::FileHandle* f = Platform::OpenFile((sys / "dsi_firmware.bin").u8string(), Platform::FileMode::Read)) {
        firmware.emplace(f);
        Platform::CloseFile(f);
        if (!firmware->Buffer()) firmware.reset();
    }
    if (!firmware) missing += " dsi_firmware.bin";
    if (!fs::exists(sys / "dsi_nand.bin")) missing += " dsi_nand.bin";
    if (!missing.empty()) { problem = "faltan:" + missing; return std::nullopt; }

    // Arranque rápido, como hace melonDS: se salta la animación del BIOS.
    *reinterpret_cast<u32*>(bios9i->data()) = 0xEAFFFFFE;
    *reinterpret_cast<u32*>(bios7i->data()) = 0xEAFFFFFE;

    // La NAND se abre sin modificarla al cargar (melonDS escribe en ella mientras se juega,
    // como haría la consola).
    Platform::FileHandle* nand_file =
        Platform::OpenFile((sys / "dsi_nand.bin").u8string(), Platform::FileMode::ReadWriteExisting);
    if (!nand_file) { problem = "no se pudo abrir dsi_nand.bin"; return std::nullopt; }
    DSi_NAND::NANDImage nand(nand_file, &(*bios7i)[0x8308]);
    if (!nand) { problem = "dsi_nand.bin no es válida o no corresponde a bios7i.bin"; return std::nullopt; }

    base.ARM9BIOS = std::move(bios9);
    base.ARM7BIOS = std::move(bios7);
    base.Firmware = std::move(*firmware);
    return DSiArgs{std::move(base), std::move(bios9i), std::move(bios7i), std::move(nand), std::nullopt, false, false};
}

// ---- Internet (Nintendo WFC con servidores de fans)
// Los servidores reconocen a cada consola por su MAC y por un identificador que el juego guarda en
// los ajustes de la Wi-Fi: si cambiaran, los códigos de amigo dejarían de valer. Van en un archivo
// aparte (internet*.bin); la MAC se inventa la primera vez, para que no haya dos consolas iguales.
constexpr size_t kWifiSettingsBytes = 3 * sizeof(Firmware::WifiAccessPoint);

void setup_internet(Firmware& firmware, bool own_firmware, int console_type, int player, const std::string& dns) {
    int ip[4] = {};
    if (std::sscanf(dns.c_str(), "%d.%d.%d.%d", &ip[0], &ip[1], &ip[2], &ip[3]) != 4) {
        log(RETRO_LOG_WARN, "[melonDS] Internet: DNS no válido (%s)\n", dns.c_str());
        return;
    }
    if (!Internet::start()) {
        log(RETRO_LOG_ERROR, "[melonDS] Internet: no se pudo iniciar la red%s\n", "");
        show_message("No se pudo iniciar la conexión a internet de la DS.");
        return;
    }
    std::string name = own_firmware ? "internet_firmware_propio" : "internet";
    if (player > 1) name += "_jugador" + std::to_string(player);
    g_melon.wifi_path = (fs::u8path(g_melon.system_dir) / (name + ".bin")).u8string();
    g_melon.wifi_own_firmware = own_firmware;

    MacAddress mac = firmware.GetHeader().MacAddr;
    std::vector<uint8_t> saved = read_file(fs::u8path(g_melon.wifi_path));
    const bool known = saved.size() == mac.size() + kWifiSettingsBytes;
    if (known) {
        std::memcpy(mac.data(), saved.data(), mac.size());
        std::memcpy(firmware.GetAccessPoints().data(), saved.data() + mac.size(), kWifiSettingsBytes);
    } else {
        std::random_device random;
        for (size_t i = 3; i < mac.size(); ++i) mac[i] = u8(random()); // los 3 primeros: el fabricante
    }
    if (!own_firmware) {
        firmware.GetHeader().MacAddr = mac;
        firmware.GetHeader().UpdateChecksum();
    }

    // Conexión 1: la Wi-Fi que simula melonDS, con el DNS del servidor elegido.
    auto& ap = firmware.GetAccessPoints()[0];
    u8 wfc_id[sizeof(ap.NintendoWFCID)];
    u8 wfc_extra[sizeof(ap.Unknown3)];
    std::memcpy(wfc_id, ap.NintendoWFCID, sizeof wfc_id);
    std::memcpy(wfc_extra, ap.Unknown3, sizeof wfc_extra);
    ap = Firmware::WifiAccessPoint(console_type);
    std::memcpy(ap.NintendoWFCID, wfc_id, sizeof wfc_id);
    std::memcpy(ap.Unknown3, wfc_extra, sizeof wfc_extra);
    for (int i = 0; i < 4; ++i) ap.PrimaryDns[i] = ap.SecondaryDns[i] = u8(ip[i]);
    firmware.UpdateChecksums();
    if (!known) melon_save_wifi(firmware);
    log(RETRO_LOG_INFO, "[melonDS] Internet activado (servidor %s)\n", dns.c_str());
}

void set_clock_to_now(NDS& nds) {
    std::time_t t = std::time(nullptr);
    std::tm local{};
#ifdef _WIN32
    localtime_s(&local, &t);
#else
    localtime_r(&t, &local);
#endif
    nds.RTC.SetDateTime(local.tm_year + 1900, local.tm_mon + 1, local.tm_mday, local.tm_hour,
                        local.tm_min, local.tm_sec);
}

// ---- Resolución aumentada: salida por la GPU
// El compositor de melonDS deja las dos pantallas en una textura de 256s x 386s (arriba la superior,
// 2s líneas de separación, abajo la inferior), con los colores en orden BGR. Se dibujan con un
// shader mínimo en su sitio del framebuffer del programa (origen abajo a la izquierda).

const char* kPresentVS = SHADER_HEADER R"(
in vec2 aPos;
in vec2 aUV;
out vec2 vUV;
void main() { vUV = aUV; gl_Position = vec4(aPos, 0.0, 1.0); }
)";
const char* kPresentFS = SHADER_HEADER R"(
uniform sampler2D uTex;
in vec2 vUV;
out vec4 oColor;
void main() { oColor = vec4(texture(uTex, vUV).bgr, 1.0); }
)";

GLuint compile_program() {
    auto shader = [](GLenum type, const char* src) {
        GLuint sh = glCreateShader(type);
        glShaderSource(sh, 1, &src, nullptr);
        glCompileShader(sh);
        GLint ok = 0;
        glGetShaderiv(sh, GL_COMPILE_STATUS, &ok);
        if (!ok) { glDeleteShader(sh); return GLuint(0); }
        return sh;
    };
    GLuint vs = shader(GL_VERTEX_SHADER, kPresentVS), fs = shader(GL_FRAGMENT_SHADER, kPresentFS);
    if (!vs || !fs) return 0;
    GLuint prog = glCreateProgram();
    glAttachShader(prog, vs);
    glAttachShader(prog, fs);
    glBindAttribLocation(prog, 0, "aPos");
    glBindAttribLocation(prog, 1, "aUV");
#ifndef __ANDROID__ // en OpenGL ES la única salida ya es la 0
    glBindFragDataLocation(prog, 0, "oColor");
#endif
    glLinkProgram(prog);
    glDeleteShader(vs);
    glDeleteShader(fs);
    GLint ok = 0;
    glGetProgramiv(prog, GL_LINK_STATUS, &ok);
    if (!ok) { glDeleteProgram(prog); return 0; }
    return prog;
}

void gl_fallback_to_software() {
    gl_mode = false; // sigue con la imagen normal (1x) por software
    retro_game_geometry g = current_geometry();
    env_cb(RETRO_ENVIRONMENT_SET_GEOMETRY, &g);
}

void gl_context_reset() {
    gl_ready = false;
#ifndef __ANDROID__ // allí las funciones vienen enlazadas (libGLESv3)
    if (!gladLoadGLLoader(reinterpret_cast<GLADloadproc>(hw_render.get_proc_address))) {
        log(RETRO_LOG_ERROR, "[melonDS] No se pudieron cargar las funciones de OpenGL%s\n", "");
        gl_fallback_to_software();
        return;
    }
#endif
    auto renderer = GLRenderer::New();
    if (!renderer) {
        log(RETRO_LOG_ERROR, "[melonDS] El renderizador OpenGL no pudo iniciarse: se usa el normal%s\n", "");
        show_message("La resolución aumentada de DS no funciona con esta tarjeta gráfica.");
        gl_fallback_to_software();
        return;
    }
    gl_program = compile_program();
    if (!gl_program) {
        log(RETRO_LOG_ERROR, "[melonDS] No se pudo compilar el shader de salida%s\n", "");
        gl_fallback_to_software();
        return;
    }
    glGenVertexArrays(1, &gl_vao);
    glGenBuffers(1, &gl_vbo);
    glBindVertexArray(gl_vao);
    glBindBuffer(GL_ARRAY_BUFFER, gl_vbo);
    glBufferData(GL_ARRAY_BUFFER, sizeof(float) * 4 * 6 * 2, nullptr, GL_STREAM_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float), nullptr);
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float), reinterpret_cast<void*>(2 * sizeof(float)));
    glBindVertexArray(0);
    renderer->SetRenderSettings(true, res_scale);
    gl_renderer = renderer.get();
    if (g_melon.nds) g_melon.nds->GPU.SetRenderer3D(std::move(renderer));
    gl_ready = true;
    log(RETRO_LOG_INFO, "[melonDS] Renderizador OpenGL a %s\n", (std::to_string(res_scale) + "x").c_str());
}

void gl_context_destroy() {
    // Con el contexto todavía activo: se vuelve al renderizador por software y se liberan los objetos.
    if (g_melon.nds && gl_renderer) g_melon.nds->GPU.SetRenderer3D(std::make_unique<SoftRenderer>());
    gl_renderer = nullptr;
    if (gl_program) glDeleteProgram(gl_program);
    if (gl_vbo) glDeleteBuffers(1, &gl_vbo);
    if (gl_vao) glDeleteVertexArrays(1, &gl_vao);
    gl_program = gl_vbo = gl_vao = 0;
    gl_ready = false;
}

// Rectángulo de color en coordenadas de la imagen (origen arriba a la izquierda).
void gl_fill(int x, int y, int w, int h, int out_h, uint32_t color) {
    glScissor(x, out_h - y - h, w, h);
    glClearColor(((color >> 16) & 0xFF) / 255.0f, ((color >> 8) & 0xFF) / 255.0f, (color & 0xFF) / 255.0f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);
}

void gl_present(NDS& nds, const Arrangement& arr, const Placement& touch_area) {
    const int s = res_scale;
    const int out_w = int(arr.w) * s, out_h = int(arr.h) * s;
    GLuint target = GLuint(hw_render.get_current_framebuffer());

    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, target);
    glDisable(GL_SCISSOR_TEST);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glViewport(0, 0, out_w, out_h);
    glClearColor(0, 0, 0, 1);
    glClear(GL_COLOR_BUFFER_BIT);

    glDisable(GL_BLEND);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_STENCIL_TEST);
    glDisable(GL_CULL_FACE);
    glUseProgram(gl_program);
    glUniform1i(glGetUniformLocation(gl_program, "uTex"), 0);
    glActiveTexture(GL_TEXTURE0);
    nds.GPU.GetRenderer3D().BindOutputTexture(nds.GPU.FrontBuffer);
    glBindVertexArray(gl_vao);
    glBindBuffer(GL_ARRAY_BUFFER, gl_vbo);

    auto draw = [&](int screen, const Placement& p) { // screen: 0 = superior, 1 = inferior
        if (!p.visible) return;
        const float tex_h = float(kScreenH * 2 + 2);
        float v0 = screen == 0 ? 0.0f : float(kScreenH + 2) / tex_h, v1 = v0 + float(kScreenH) / tex_h;
        float x0 = 2.0f * p.x / arr.w - 1.0f, x1 = 2.0f * (p.x + int(kScreenW) * p.scale) / arr.w - 1.0f;
        float y0 = 1.0f - 2.0f * p.y / arr.h, y1 = 1.0f - 2.0f * (p.y + int(kScreenH) * p.scale) / arr.h;
        const float verts[6][4] = {{x0, y0, 0, v0}, {x1, y0, 1, v0}, {x0, y1, 0, v1},
                                   {x1, y0, 1, v0}, {x1, y1, 1, v1}, {x0, y1, 0, v1}};
        GLint filter = p.scale == 1 ? GL_NEAREST : GL_LINEAR;
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, filter);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, filter);
        glBufferSubData(GL_ARRAY_BUFFER, 0, sizeof(verts), verts);
        glDrawArrays(GL_TRIANGLES, 0, 6);
    };
    draw(swapped ? 1 : 0, arr.first);
    draw(swapped ? 0 : 1, arr.second);
    glBindVertexArray(0);
    glUseProgram(0);

    // Cursor del stick derecho: una cruz hecha con rectángulos.
    if (stick_cursor.visible_frames > 0 && touch_area.visible) {
        glBindFramebuffer(GL_FRAMEBUFFER, target);
        glEnable(GL_SCISSOR_TEST);
        int u = touch_area.scale * s; // tamaño de un píxel de la DS en la imagen
        int cx = touch_area.x * s + int(stick_cursor.x) * u, cy = touch_area.y * s + int(stick_cursor.y) * u;
        for (int pass = 0; pass < 2; ++pass) {
            uint32_t color = pass == 0 ? 0x202020u : 0xFFFFFFu;
            int r = pass == 0 ? u : 0; // borde oscuro alrededor
            for (int side = -1; side <= 1; side += 2) {
                int a = side < 0 ? cx - 5 * u : cx + 2 * u, b = side < 0 ? cy - 5 * u : cy + 2 * u;
                gl_fill(a - r, cy - r, 4 * u + 2 * r, u + 2 * r, out_h, color);      // brazo horizontal
                gl_fill(cx - r, b - r, u + 2 * r, 4 * u + 2 * r, out_h, color);      // brazo vertical
            }
        }
        gl_fill(cx, cy, u, u, out_h, 0xFFFFFFu);
        glDisable(GL_SCISSOR_TEST);
    }
    video_cb(RETRO_HW_FRAME_BUFFER_VALID, unsigned(out_w), unsigned(out_h), 0);
}

// Botones de la DS en el orden de su registro KEYINPUT (bit = 0 significa pulsado).
const unsigned kKeyOrder[12] = {
    RETRO_DEVICE_ID_JOYPAD_A,     RETRO_DEVICE_ID_JOYPAD_B,    RETRO_DEVICE_ID_JOYPAD_SELECT,
    RETRO_DEVICE_ID_JOYPAD_START, RETRO_DEVICE_ID_JOYPAD_RIGHT, RETRO_DEVICE_ID_JOYPAD_LEFT,
    RETRO_DEVICE_ID_JOYPAD_UP,    RETRO_DEVICE_ID_JOYPAD_DOWN, RETRO_DEVICE_ID_JOYPAD_R,
    RETRO_DEVICE_ID_JOYPAD_L,     RETRO_DEVICE_ID_JOYPAD_X,    RETRO_DEVICE_ID_JOYPAD_Y,
};

} // namespace

// ================================================================== API libretro

void melon_save_wifi(const Firmware& firmware) {
    if (g_melon.wifi_path.empty()) return;
    const auto& mac = firmware.GetHeader().MacAddr;
    std::ofstream f(fs::u8path(g_melon.wifi_path), std::ios::binary | std::ios::trunc);
    f.write(reinterpret_cast<const char*>(mac.data()), std::streamsize(mac.size()));
    f.write(reinterpret_cast<const char*>(firmware.GetAccessPoints().data()), std::streamsize(kWifiSettingsBytes));
    if (!f) log(RETRO_LOG_ERROR, "[melonDS] No se pudo guardar %s\n", g_melon.wifi_path.c_str());
}

RETRO_API void retro_set_environment(retro_environment_t cb) {
    env_cb = cb;
    static const retro_variable vars[] = {
        {"melonds_layout", "Disposición de pantallas; vertical|horizontal|grande|una"},
        {"melonds_swap", "Intercambiar pantallas; no|si"},
        {"melonds_bios", "BIOS y firmware; propias si están|siempre las libres"},
        {"melonds_consola", "Consola; DS|DSi (necesita tus archivos de DSi)"},
        {"melonds_resolucion", "Resolución interna (DS); 1|2|3|4|5"},
        {"melonds_idioma", "Idioma de la consola (firmware generado); español|inglés|francés|alemán|italiano|japonés"},
        {nullptr, nullptr},
    };
    cb(RETRO_ENVIRONMENT_SET_VARIABLES, const_cast<retro_variable*>(vars));
    retro_log_callback logging{};
    if (cb(RETRO_ENVIRONMENT_GET_LOG_INTERFACE, &logging)) g_melon.log = logging.log;
}
RETRO_API void retro_set_video_refresh(retro_video_refresh_t cb) { video_cb = cb; }
RETRO_API void retro_set_audio_sample(retro_audio_sample_t) {}
RETRO_API void retro_set_audio_sample_batch(retro_audio_sample_batch_t cb) { audio_batch_cb = cb; }
RETRO_API void retro_set_input_poll(retro_input_poll_t cb) { input_poll_cb = cb; }
RETRO_API void retro_set_input_state(retro_input_state_t cb) { input_state_cb = cb; }

RETRO_API void retro_init(void) {}
RETRO_API void retro_deinit(void) { g_melon.nds.reset(); }
RETRO_API unsigned retro_api_version(void) { return RETRO_API_VERSION; }

RETRO_API void retro_get_system_info(retro_system_info* info) {
    std::memset(info, 0, sizeof(*info));
    info->library_name = "melonDS";
    info->library_version = "1.1";
    info->valid_extensions = "nds";
    info->need_fullpath = false;
}

RETRO_API void retro_get_system_av_info(retro_system_av_info* info) {
    std::memset(info, 0, sizeof(*info));
    info->geometry = current_geometry();

    info->timing.fps = kFps;
    info->timing.sample_rate = kSampleRate;
}

RETRO_API void retro_set_controller_port_device(unsigned, unsigned) {}

// Datos del dueño de la consola (variables ocultas; vacías, los de melonDS). Algunos juegos los usan.
void set_user(Firmware::UserData& user) {
    std::string nick = get_variable("maxds_apodo");
    if (!nick.empty()) {
        std::u16string name;
        for (size_t i = 0; i < nick.size() && name.size() < 10;) { // UTF-8 a UTF-16 (sin emojis: la DS no los tiene)
            unsigned char c = static_cast<unsigned char>(nick[i]);
            size_t len = c < 0x80 ? 1 : c < 0xE0 ? 2 : c < 0xF0 ? 3 : 4;
            if (i + len > nick.size()) break;
            unsigned v = len == 1 ? c : c & (0xFF >> (len + 1));
            for (size_t k = 1; k < len; ++k) v = (v << 6) | (static_cast<unsigned char>(nick[i + k]) & 0x3F);
            if (len < 4) name += char16_t(v);
            i += len;
        }
        std::memset(user.Nickname, 0, sizeof(user.Nickname));
        std::copy(name.begin(), name.end(), user.Nickname);
        user.NameLength = u16(name.size());
    }
    std::string color = get_variable("maxds_color"), birthday = get_variable("maxds_cumple"); // 0-15; "dia/mes"
    if (!color.empty()) user.FavoriteColor = u8(std::clamp(std::atoi(color.c_str()), 0, 15));
    int day = 0, month = 0;
    if (std::sscanf(birthday.c_str(), "%d/%d", &day, &month) == 2 && day >= 1 && day <= 31 && month >= 1 && month <= 12) {
        user.BirthdayDay = u8(day);
        user.BirthdayMonth = u8(month);
    }
}

// Ranura GBA (solo DS): el programa da la ROM de GBA en la variable oculta "maxds_gba_rom".
// Su partida se guarda en <saves>/GBA/<nombre>.sav.
void insert_gba_cart(bool is_dsi) {
    g_melon.gba_save_path.clear();
    {
        std::lock_guard<std::mutex> lock(g_melon.save_lock);
        g_melon.gba_save_data.clear();
        g_melon.gba_save_dirty = false;
    }
    std::string path = get_variable("maxds_gba_rom");
    if (path.empty()) return;
    // En vez de un juego, un accesorio de los que se ponían ahí ("vibracion" o "memoria").
    if (path == "vibracion" || path == "memoria") {
        if (is_dsi) return;
        g_melon.nds->SetGBACart(GBACart::LoadAddon(path == "memoria" ? GBAAddon_RAMExpansion : GBAAddon_RumblePak, &g_melon));
        return;
    }
    if (is_dsi) { show_message("La DSi no tiene ranura de GBA: el cartucho de GBA no se usa."); return; }
    fs::path rom_path = fs::u8path(path);
    std::vector<uint8_t> rom = read_file(rom_path);
    if (rom.empty()) { show_message("No se pudo leer el juego de GBA: " + rom_path.filename().u8string()); return; }
    fs::path save = fs::u8path(g_melon.save_dir) / "GBA" / (rom_path.stem().u8string() + ".sav");
    std::vector<uint8_t> sram = read_file(save);
    auto cart = GBACart::ParseROM(rom.data(), u32(rom.size()), sram.empty() ? nullptr : sram.data(), u32(sram.size()), &g_melon);
    if (!cart) { show_message("No es un juego de GBA válido: " + rom_path.filename().u8string()); return; }
    {
        std::lock_guard<std::mutex> lock(g_melon.save_lock);
        g_melon.gba_save_data = sram;
    }
    g_melon.gba_save_path = save.u8string();
    g_melon.nds->SetGBACart(std::move(cart));
    log(RETRO_LOG_INFO, "[melonDS] Ranura GBA: %s\n", rom_path.u8string().c_str());
    show_message("Ranura GBA: " + rom_path.stem().u8string());
}

void open_microphone() {
    if (g_melon.mic) return;
    retro_microphone_interface iface{};
    iface.interface_version = RETRO_MICROPHONE_INTERFACE_VERSION;
    if (!env_cb(RETRO_ENVIRONMENT_GET_MICROPHONE_INTERFACE, &iface) || !iface.open_mic) return;
    retro_microphone_params_t params{48000};
    g_melon.mic_iface = iface;
    g_melon.mic = iface.open_mic(&params);
    if (g_melon.mic) iface.set_mic_state(g_melon.mic, false); // se enciende cuando el juego escucha
}

void close_microphone() {
    if (g_melon.mic) g_melon.mic_iface.close_mic(g_melon.mic);
    g_melon.mic = nullptr;
}

RETRO_API bool retro_load_game(const retro_game_info* game) {
    if (!game || !game->data || game->size == 0) return false;

    retro_pixel_format fmt = RETRO_PIXEL_FORMAT_XRGB8888;
    if (!env_cb(RETRO_ENVIRONMENT_SET_PIXEL_FORMAT, &fmt)) return false;
    read_options();

    // Resolución aumentada: se pide la GPU (OpenGL 3.2) solo si el usuario la quiere.
    gl_mode = false;
    res_scale = wanted_scale();
    if (res_scale > 1) {
        hw_render = retro_hw_render_callback{};
#ifdef __ANDROID__
        hw_render.context_type = RETRO_HW_CONTEXT_OPENGLES_VERSION;
#else
        hw_render.context_type = RETRO_HW_CONTEXT_OPENGL_CORE;
#endif
        hw_render.version_major = 3;
        hw_render.version_minor = 2;
        hw_render.bottom_left_origin = true;
        hw_render.context_reset = gl_context_reset;
        hw_render.context_destroy = gl_context_destroy;
        gl_mode = env_cb(RETRO_ENVIRONMENT_SET_HW_RENDER, &hw_render);
        if (!gl_mode) log(RETRO_LOG_WARN, "[melonDS] Sin OpenGL 3.2: se usa la resolución original%s\n", "");
    }

    g_melon.system_dir = (fs::u8path(dir_from_env(RETRO_ENVIRONMENT_GET_SYSTEM_DIRECTORY)) / "melonDS").u8string();
    g_melon.save_dir = dir_from_env(RETRO_ENVIRONMENT_GET_SAVE_DIRECTORY);
    std::error_code ec;
    fs::create_directories(fs::u8path(g_melon.system_dir), ec);

    fs::path rom_path = fs::u8path(game->path ? game->path : "juego.nds");
    g_melon.rom_name = rom_path.filename().u8string();
    // Multijugador local: cada ventana es un jugador (1..4) con su propia partida.
#ifdef __ANDROID__
    // Cada móvil es una consola: el número lo da la partida a la que se unió, y la partida guardada es la de siempre.
    int player = std::max(LocalMP::player(), 1);
    std::string suffix;
#else
    int player = std::clamp(std::atoi(get_variable("maxds_jugador")), 1, LocalMP::kMaxPlayers);
    std::string suffix = player > 1 ? " (jugador " + std::to_string(player) + ")" : "";
#endif
    g_melon.save_path = (fs::u8path(g_melon.save_dir) / rom_path.stem()).u8string() + suffix + ".sav";
#ifndef __ANDROID__
    connect_lan(get_variable("maxds_lan"));
#endif
    if (LocalMP::init(player)) {
        player = std::max(LocalMP::player(), 1); // por Wi-Fi, el número lo da la partida
        log(RETRO_LOG_INFO, "[melonDS] Inalámbrico local: jugador %s\n", std::to_string(player).c_str());
    }

    // ---- BIOS y firmware
    NDSArgs args{};
    fs::path sys = fs::u8path(g_melon.system_dir);
    auto bios9 = load_bios<ARM9BIOSImage>(sys / "bios9.bin");
    auto bios7 = load_bios<ARM7BIOSImage>(sys / "bios7.bin");
    std::optional<Firmware> firmware;
    if (Platform::FileHandle* f = Platform::OpenFile((sys / "firmware.bin").u8string(), Platform::FileMode::Read)) {
        firmware.emplace(f);
        Platform::CloseFile(f);
        if (!firmware->Buffer()) firmware.reset();
    }
    bool use_own = std::string(get_variable("melonds_bios")) != "siempre las libres";
    if (use_own && bios9 && bios7 && firmware) {
        args.ARM9BIOS = std::move(bios9);
        args.ARM7BIOS = std::move(bios7);
        args.Firmware = std::move(*firmware);
        log(RETRO_LOG_INFO, "[melonDS] Usando BIOS y firmware de %s\n", g_melon.system_dir.c_str());
    } else {
        // Firmware generado: idioma elegido por el usuario.
        Firmware generated(0);
        std::string lang = get_variable("melonds_idioma");
        Firmware::Language language = lang == "inglés" ? Firmware::English : lang == "francés" ? Firmware::French
                                    : lang == "alemán" ? Firmware::German : lang == "italiano" ? Firmware::Italian
                                    : lang == "japonés" ? Firmware::Japanese : Firmware::Spanish;
        for (int i = 0; i < 2; ++i) { // los dos bloques de ajustes de usuario
            auto& user = generated.GetUserData()[i];
            user.Settings = static_cast<u16>((user.Settings & ~u16(Firmware::Reserved)) | language);
            set_user(user);
            user.UpdateChecksum();
        }
        args.Firmware = std::move(generated);
        log(RETRO_LOG_INFO, "[melonDS] Usando BIOS libres (FreeBIOS) y firmware generado (%s)\n", lang.c_str());
    }
    if (player > 1) { // otra dirección MAC para que las consolas se distingan (como hace melonDS)
        auto& header = args.Firmware.GetHeader();
        MacAddress mac = header.MacAddr;
        mac[3] += player - 1;
        mac[4] += (player - 1) * 0x44;
        mac[5] += (player - 1) * 0x10;
        mac[0] &= 0xFC;
        header.MacAddr = mac;
        header.UpdateChecksum();
        args.Firmware.UpdateChecksums();
    }
    g_melon.wifi_path.clear();
    const std::string dns = get_variable("maxds_dns");
    const bool generated = args.Firmware.GetHeader().Identifier == GENERATED_FIRMWARE_IDENTIFIER;
    const bool want_dsi = std::string(get_variable("melonds_consola")).rfind("DSi", 0) == 0;
    if (!dns.empty() && !want_dsi) setup_internet(args.Firmware, !generated, 0, player, dns);
#ifdef JIT_ENABLED
    // Android: el recompilador (JIT) hace falta para ir a velocidad completa en un móvil.
    // "maxds_jit" = no lo apaga (modo compatible, más lento).
    if (std::string(get_variable("maxds_jit")) == "no") {
        args.JIT = std::nullopt;
    } else {
        JITArgs jit{};
        jit.FastMemory = sysconf(_SC_PAGESIZE) == 4096; // melonDS supone páginas de 4 KB
        args.JIT = jit;
    }
#else
    args.JIT = std::nullopt; // compilado sin JIT (Visual Studio)
#endif
    args.OutputSampleRate = kSampleRate;
    args.Interpolation = AudioInterpolation::Cubic;

    // ---- Partida guardada existente
    NDSCart::NDSCartArgs cart_args{};
    std::vector<uint8_t> save = read_file(fs::u8path(g_melon.save_path));
    if (!save.empty()) {
        cart_args.SRAM = std::make_unique<u8[]>(save.size());
        std::memcpy(cart_args.SRAM.get(), save.data(), save.size());
        cart_args.SRAMLength = static_cast<u32>(save.size());
        log(RETRO_LOG_INFO, "[melonDS] Partida cargada de %s\n", g_melon.save_path.c_str());
    }
    {
        std::lock_guard<std::mutex> lock(g_melon.save_lock);
        g_melon.save_data = save;
        g_melon.save_dirty = false;
    }

    // ---- Cartucho
    auto rom = std::make_unique<u8[]>(game->size);
    std::memcpy(rom.get(), game->data, game->size);
    auto cart = NDSCart::ParseROM(std::move(rom), static_cast<u32>(game->size), &g_melon, std::move(cart_args));
    if (!cart) {
        log(RETRO_LOG_ERROR, "[melonDS] No es una ROM de DS válida%s\n", "");
        return false;
    }

    // ---- Consola
    g_melon.stopped = false;
    open_microphone();
    retro_rumble_interface rumble{};
    g_melon.rumble = env_cb(RETRO_ENVIRONMENT_GET_RUMBLE_INTERFACE, &rumble) ? rumble.set_rumble_state : nullptr;
    std::string console = get_variable("melonds_consola");
    std::optional<DSiArgs> dsi_args;
    if (console.rfind("DSi", 0) == 0) {
        std::string problem;
        dsi_args = make_dsi_args(args, sys, problem);
        if (dsi_args) {
            log(RETRO_LOG_INFO, "[melonDS] Modo DSi con los archivos de %s\n", g_melon.system_dir.c_str());
        } else {
            log(RETRO_LOG_WARN, "[melonDS] Modo DSi no disponible (%s): se usa DS\n", problem.c_str());
            show_message("Modo DSi no disponible (" + problem + "). Se usa DS.");
        }
    }
    if (!dns.empty() && want_dsi) {
        if (dsi_args) setup_internet(dsi_args->Firmware, true, 1, player, dns);
        else setup_internet(args.Firmware, !generated, 0, player, dns);
    }
    if (dsi_args) g_melon.nds = std::make_unique<DSi>(std::move(*dsi_args), &g_melon);
    else g_melon.nds = std::make_unique<NDS>(std::move(args), &g_melon);
    g_melon.nds->SetNDSCart(std::move(cart));
    insert_gba_cart(dsi_args.has_value());
    g_melon.nds->Reset();
#ifdef __ANDROID__
    // El 3D en su propio hilo: los móviles tienen muchos núcleos, pero más lentos que los de un PC.
    static_cast<SoftRenderer&>(g_melon.nds->GPU.GetRenderer3D()).SetThreaded(true, g_melon.nds->GPU);
#endif
    set_clock_to_now(*g_melon.nds);
    if (g_melon.nds->NeedsDirectBoot()) g_melon.nds->SetupDirectBoot(g_melon.rom_name);
    g_melon.nds->Start();
    return true;
}

RETRO_API bool retro_load_game_special(unsigned, const retro_game_info*, size_t) { return false; }

RETRO_API void retro_unload_game(void) {
    melon_flush_save(true);
    gl_renderer = nullptr;
    gl_mode = gl_ready = false;
    LocalMP::shutdown();
    Internet::stop();
    g_melon.wifi_path.clear();
    g_melon.nds.reset();
    close_microphone();
}

#ifndef __ANDROID__
// Para el programa: el estado de la partida por Wi-Fi (Lan::status) y salir de ella sin cerrar el juego.
extern "C" RETRO_API int maxds_lan_poll(char* out, int size) {
    const std::string s = Lan::status();
    if (!out || size <= int(s.size())) return 0;
    std::memcpy(out, s.c_str(), s.size() + 1);
    return int(s.size());
}
extern "C" RETRO_API void maxds_lan_leave(void) { Lan::leave(); }
#endif

// Escribe ya la partida pendiente (Android puede cerrar el programa en cuanto pasa a segundo plano).
extern "C" RETRO_API void maxds_flush_save(void) { melon_flush_save(true); }

// Memoria tal como la numera RetroAchievements: 0 = RAM principal, 0x1000000 = DTCM.
extern "C" RETRO_API uint32_t maxds_read_memory(uint32_t address, uint8_t* out, uint32_t count) {
    NDS* nds = g_melon.nds.get();
    if (!nds) return 0;
    const bool dtcm = address >= 0x1000000;
    const u8* memory = dtcm ? nds->ARM9.DTCM : nds->MainRAM;
    const u32 size = dtcm ? DTCMPhysicalSize : nds->MainRAMMask + 1;
    if (dtcm) address -= 0x1000000;
    if (address >= size) return 0;
    count = std::min(count, size - address);
    std::memcpy(out, memory + address, count);
    return count;
}

RETRO_API void retro_reset(void) {
    if (!g_melon.nds) return;
    melon_flush_save(true);
    g_melon.nds->Reset();
    set_clock_to_now(*g_melon.nds);
    if (g_melon.nds->NeedsDirectBoot()) g_melon.nds->SetupDirectBoot(g_melon.rom_name);
    g_melon.nds->Start();
}

RETRO_API void retro_run(void) {
    NDS* nds = g_melon.nds.get();
    input_poll_cb();
    if (!nds) return;
    LocalMP::new_frame();

    // Botones
    u32 mask = 0xFFF;
    for (unsigned i = 0; i < 12; ++i)
        if (input_state_cb(0, RETRO_DEVICE_JOYPAD, 0, kKeyOrder[i])) mask &= ~(1u << i);
    nds->SetKeyMask(mask);

    // Opciones cambiadas desde el programa (disposición de pantallas)
    bool updated = false;
    if (env_cb(RETRO_ENVIRONMENT_GET_VARIABLE_UPDATE, &updated) && updated && read_options()) {
        retro_game_geometry g = current_geometry();
        env_cb(RETRO_ENVIRONMENT_SET_GEOMETRY, &g);
        std::memset(framebuffer, 0, sizeof(framebuffer));
    }
    Arrangement arr = arrangement();
    // Dónde está la pantalla inferior (la táctil) dentro de la imagen.
    const Placement& touch_area = swapped ? arr.first : arr.second;

    // Pantalla táctil: el puntero sobre la pantalla inferior
    bool touching = false;
    bool stick_press = update_stick_cursor();
    if (touch_area.visible && stick_press) {
        nds->TouchScreen(static_cast<u16>(stick_cursor.x), static_cast<u16>(stick_cursor.y));
        touching = true;
    } else if (touch_area.visible && input_state_cb(0, RETRO_DEVICE_POINTER, 0, RETRO_DEVICE_ID_POINTER_PRESSED)) {
        int px = input_state_cb(0, RETRO_DEVICE_POINTER, 0, RETRO_DEVICE_ID_POINTER_X);
        int py = input_state_cb(0, RETRO_DEVICE_POINTER, 0, RETRO_DEVICE_ID_POINTER_Y);
        int ox = (px + 0x7FFF) * int(arr.w) / 0xFFFE, oy = (py + 0x7FFF) * int(arr.h) / 0xFFFE;
        int x = (ox - touch_area.x) / touch_area.scale, y = (oy - touch_area.y) / touch_area.scale;
        if (x >= 0 && y >= 0 && x < int(kScreenW) && y < int(kScreenH)) {
            nds->TouchScreen(static_cast<u16>(x), static_cast<u16>(y));
            touching = true;
        }
    }
    if (!touching) nds->ReleaseScreen();

    if (!g_melon.stopped) nds->RunFrame();

    if (gl_mode) {
        if (gl_ready) gl_present(*nds, arr, touch_area);
        else video_cb(nullptr, arr.w * res_scale, arr.h * res_scale, 0); // repite la imagen anterior
        int available = std::min(nds->SPU.GetOutputSize(), 4096);
        if (available > 0) {
            int got = nds->SPU.ReadOutput(audio_buffer, available);
            if (got > 0) audio_batch_cb(audio_buffer, static_cast<size_t>(got));
        }
        melon_flush_save(false);
        return;
    }

    // Imagen: colocar las dos pantallas según la disposición elegida
    int front = nds->GPU.FrontBuffer;
    const u32* top = nds->GPU.Framebuffer[front][0].get();
    const u32* bottom = nds->GPU.Framebuffer[front][1].get();
    if (top && bottom) {
        const u32* first = swapped ? bottom : top;
        const u32* second = swapped ? top : bottom;
        blit(first, arr.first, arr.w);
        if (arr.second.visible) blit(second, arr.second, arr.w);
        draw_stick_cursor(touch_area, arr.w);
    }
    video_cb(framebuffer, arr.w, arr.h, arr.w * 4);
    // Sonido
    int available = std::min(nds->SPU.GetOutputSize(), 4096);
    if (available > 0) {
        int got = nds->SPU.ReadOutput(audio_buffer, available);
        if (got > 0) audio_batch_cb(audio_buffer, static_cast<size_t>(got));
    }

    melon_flush_save(false);
}

// ---- Estados guardados
// El programa pide primero el tamaño y justo después los datos: guardamos el estado una vez
// al pedir el tamaño y lo entregamos al pedir los datos (como hace Azahar).
namespace {
// Búferes que se reutilizan: el estado de DS ocupa ~19 MB y crearlo de cero cada vez
// (reservar y tocar la memoria) cuesta más que el propio guardado. Rebobinar lo pide a menudo.
std::vector<u8> state_buf, backup_buf, load_buf;
u32 state_len = 0;
bool state_ready = false;

bool save_into(std::vector<u8>& buf, u32& len) {
    if (buf.size() < Savestate::DEFAULT_SIZE) buf.resize(Savestate::DEFAULT_SIZE);
    Savestate st(buf.data(), u32(buf.size()), true);
    if (st.Error || !g_melon.nds->DoSavestate(&st) || st.Error) return false;
    st.Finish();
    len = st.Length();
    return true;
}
} // namespace

RETRO_API size_t retro_serialize_size(void) {
    state_ready = false;
    if (!g_melon.nds) return 0;
    if (!save_into(state_buf, state_len)) {
        log(RETRO_LOG_ERROR, "[melonDS] No se pudo crear el estado guardado%s\n", "");
        return 0;
    }
    state_ready = true;
    return state_len;
}

RETRO_API bool retro_serialize(void* data, size_t size) {
    if (!state_ready && retro_serialize_size() == 0) return false;
    state_ready = false;
    if (size < state_len) return false;
    std::memcpy(data, state_buf.data(), state_len);
    return true;
}

RETRO_API bool retro_unserialize(const void* data, size_t size) {
    NDS* nds = g_melon.nds.get();
    if (!nds || !data || size == 0) return false;
    state_ready = false;

    // Copia del estado actual por si el archivo está dañado o es de otra versión.
    u32 backup_len = 0;
    if (!save_into(backup_buf, backup_len)) return false;

    load_buf.assign(static_cast<const u8*>(data), static_cast<const u8*>(data) + size);
    {
        Savestate state(load_buf.data(), static_cast<u32>(load_buf.size()), false);
        if (!state.Error && nds->DoSavestate(&state) && !state.Error) return true;
    }
    log(RETRO_LOG_ERROR, "[melonDS] El estado guardado no es válido; se mantiene la partida actual%s\n", "");
    Savestate backup(backup_buf.data(), backup_len, false);
    nds->DoSavestate(&backup);
    return false;
}// Trucos Action Replay: pares "XXXXXXXX YYYYYYYY" separados por '+', espacios o saltos de línea.
RETRO_API void retro_cheat_reset(void) {
    if (g_melon.nds) g_melon.nds->AREngine.Cheats.clear();
}

RETRO_API void retro_cheat_set(unsigned index, bool enabled, const char* code) {
    if (!g_melon.nds || !code) return;
    ARCode ar{};
    ar.Parent = nullptr;
    ar.Name = "Truco " + std::to_string(index);
    ar.Enabled = enabled;
    std::string hex;
    auto flush = [&] {
        if (hex.size() == 8) ar.Code.push_back(u32(std::strtoul(hex.c_str(), nullptr, 16)));
        hex.clear();
    };
    for (const char* p = code; *p; ++p) {
        if (std::isxdigit(static_cast<unsigned char>(*p))) hex += *p;
        else flush();
    }
    flush();
    if (ar.Code.empty() || ar.Code.size() % 2 != 0) {
        log(RETRO_LOG_WARN, "[melonDS] Truco %s ignorado: el código no es válido\n", std::to_string(index).c_str());
        return;
    }
    g_melon.nds->AREngine.Cheats.push_back(std::move(ar));
}
RETRO_API unsigned retro_get_region(void) { return RETRO_REGION_NTSC; }
RETRO_API void* retro_get_memory_data(unsigned) { return nullptr; }
RETRO_API size_t retro_get_memory_size(unsigned) { return 0; }
