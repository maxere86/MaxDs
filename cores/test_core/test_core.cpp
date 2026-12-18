// Núcleo libretro de prueba: no emula nada, sirve para comprobar el programa anfitrión.
//  - Barras de color arriba (para verificar que los colores salen bien)
//  - Fondo animado (para verificar que corre a 60 fps)
//  - Cuadrado que se mueve con la cruceta; se pone rojo y suena un pitido con A
//  - Cruz amarilla donde se hace clic (pantalla táctil / puntero)

#include <cmath>
#include <cstdint>
#include <cstring>
#include "libretro.h"

namespace {

constexpr unsigned kWidth = 320, kHeight = 240;
constexpr double kSampleRate = 44100.0, kFps = 60.0;
constexpr unsigned kSamplesPerFrame = 735; // 44100 / 60

retro_environment_t env_cb;
retro_video_refresh_t video_cb;
retro_audio_sample_t audio_cb;
retro_audio_sample_batch_t audio_batch_cb;
retro_input_poll_t input_poll_cb;
retro_input_state_t input_state_cb;
retro_log_printf_t log_cb;

uint32_t framebuffer[kWidth * kHeight];
int16_t audio_buffer[kSamplesPerFrame * 2];
unsigned frame_count;
int box_x, box_y;
double phase;

void fill_rect(int x0, int y0, int w, int h, uint32_t color) {
    for (int y = y0; y < y0 + h; ++y)
        for (int x = x0; x < x0 + w; ++x)
            if (x >= 0 && y >= 0 && x < int(kWidth) && y < int(kHeight))
                framebuffer[y * kWidth + x] = color;
}

void reset_state() {
    frame_count = 0;
    box_x = kWidth / 2 - 8;
    box_y = kHeight / 2 - 8;
    phase = 0.0;
}

} // namespace

RETRO_API void retro_set_environment(retro_environment_t cb) {
    env_cb = cb;
    bool no_game = true;
    cb(RETRO_ENVIRONMENT_SET_SUPPORT_NO_GAME, &no_game);
    retro_log_callback logging{};
    if (cb(RETRO_ENVIRONMENT_GET_LOG_INTERFACE, &logging)) log_cb = logging.log;
}
RETRO_API void retro_set_video_refresh(retro_video_refresh_t cb) { video_cb = cb; }
RETRO_API void retro_set_audio_sample(retro_audio_sample_t cb) { audio_cb = cb; }
RETRO_API void retro_set_audio_sample_batch(retro_audio_sample_batch_t cb) { audio_batch_cb = cb; }
RETRO_API void retro_set_input_poll(retro_input_poll_t cb) { input_poll_cb = cb; }
RETRO_API void retro_set_input_state(retro_input_state_t cb) { input_state_cb = cb; }

RETRO_API void retro_init(void) { reset_state(); }
RETRO_API void retro_deinit(void) {}
RETRO_API unsigned retro_api_version(void) { return RETRO_API_VERSION; }

RETRO_API void retro_get_system_info(retro_system_info* info) {
    std::memset(info, 0, sizeof(*info));
    info->library_name = "Nucleo de prueba";
    info->library_version = "1.0";
    info->valid_extensions = "";
    info->need_fullpath = false;
}

RETRO_API void retro_get_system_av_info(retro_system_av_info* info) {
    std::memset(info, 0, sizeof(*info));
    info->geometry.base_width = kWidth;
    info->geometry.base_height = kHeight;
    info->geometry.max_width = kWidth;
    info->geometry.max_height = kHeight;
    info->geometry.aspect_ratio = 4.0f / 3.0f;
    info->timing.fps = kFps;
    info->timing.sample_rate = kSampleRate;
}

RETRO_API void retro_set_controller_port_device(unsigned, unsigned) {}
RETRO_API void retro_reset(void) { reset_state(); }

RETRO_API void retro_run(void) {
    input_poll_cb();

    // Entrada
    if (input_state_cb(0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_LEFT))  box_x -= 2;
    if (input_state_cb(0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_RIGHT)) box_x += 2;
    if (input_state_cb(0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_UP))    box_y -= 2;
    if (input_state_cb(0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_DOWN))  box_y += 2;
    box_x = box_x < 0 ? 0 : (box_x > int(kWidth) - 16 ? int(kWidth) - 16 : box_x);
    box_y = box_y < 40 ? 40 : (box_y > int(kHeight) - 16 ? int(kHeight) - 16 : box_y);
    bool a = input_state_cb(0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_A) != 0;

    // Fondo animado
    for (unsigned y = 0; y < kHeight; ++y)
        for (unsigned x = 0; x < kWidth; ++x)
            framebuffer[y * kWidth + x] =
                (((x + frame_count) & 0x7F) << 16) | (((y + frame_count / 2) & 0x7F) << 8) | 0x60;

    // Barras de color: blanco, amarillo, cian, verde, magenta, rojo, azul, negro
    static const uint32_t bars[8] = {0xFFFFFF, 0xFFFF00, 0x00FFFF, 0x00FF00,
                                     0xFF00FF, 0xFF0000, 0x0000FF, 0x000000};
    for (int i = 0; i < 8; ++i) fill_rect(i * 40, 0, 40, 40, bars[i]);

    // Cuadrado controlable
    fill_rect(box_x, box_y, 16, 16, a ? 0xFF2020 : 0xFFFFFF);

    // Puntero / pantalla táctil
    if (input_state_cb(0, RETRO_DEVICE_POINTER, 0, RETRO_DEVICE_ID_POINTER_PRESSED)) {
        int px = (input_state_cb(0, RETRO_DEVICE_POINTER, 0, RETRO_DEVICE_ID_POINTER_X) + 0x7FFF) * int(kWidth) / 0xFFFE;
        int py = (input_state_cb(0, RETRO_DEVICE_POINTER, 0, RETRO_DEVICE_ID_POINTER_Y) + 0x7FFF) * int(kHeight) / 0xFFFE;
        fill_rect(px - 6, py, 13, 1, 0xFFFF00);
        fill_rect(px, py - 6, 1, 13, 0xFFFF00);
    }

    video_cb(framebuffer, kWidth, kHeight, kWidth * sizeof(uint32_t));

    // Audio: pitido de 440 Hz mientras se pulsa A
    for (unsigned i = 0; i < kSamplesPerFrame; ++i) {
        int16_t s = 0;
        if (a) {
            s = static_cast<int16_t>(std::sin(phase) * 6000.0);
            phase += 2.0 * 3.14159265358979 * 440.0 / kSampleRate;
            if (phase > 2.0 * 3.14159265358979) phase -= 2.0 * 3.14159265358979;
        }
        audio_buffer[i * 2] = audio_buffer[i * 2 + 1] = s;
    }
    audio_batch_cb(audio_buffer, kSamplesPerFrame);

    ++frame_count;
}

RETRO_API size_t retro_serialize_size(void) { return 0; }
RETRO_API bool retro_serialize(void*, size_t) { return false; }
RETRO_API bool retro_unserialize(const void*, size_t) { return false; }
RETRO_API void retro_cheat_reset(void) {}
RETRO_API void retro_cheat_set(unsigned, bool, const char*) {}

RETRO_API bool retro_load_game(const retro_game_info*) {
    retro_pixel_format fmt = RETRO_PIXEL_FORMAT_XRGB8888;
    if (!env_cb(RETRO_ENVIRONMENT_SET_PIXEL_FORMAT, &fmt)) return false;
    if (log_cb) log_cb(RETRO_LOG_INFO, "Nucleo de prueba listo (XRGB8888 %ux%u)\n", kWidth, kHeight);
    return true;
}
RETRO_API bool retro_load_game_special(unsigned, const retro_game_info*, size_t) { return false; }
RETRO_API void retro_unload_game(void) {}
RETRO_API unsigned retro_get_region(void) { return RETRO_REGION_NTSC; }
RETRO_API void* retro_get_memory_data(unsigned) { return nullptr; }
RETRO_API size_t retro_get_memory_size(unsigned) { return 0; }
