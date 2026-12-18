#include "motion.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace Motion {
namespace {

constexpr float kPi = 3.14159265f;
constexpr float kSensitivity = 0.01f;            // radianes por píxel arrastrado
constexpr float kMaxTilt = kPi / 2;              // 90 grados como mucho
constexpr float kFrameRate = 60.0f;

struct Vec3 { float x = 0, y = 0, z = 0; };
struct Quat { Vec3 v; float w = 1; };

Quat mul(const Quat& a, const Quat& b) {
    return {{a.w * b.v.x + a.v.x * b.w + a.v.y * b.v.z - a.v.z * b.v.y,
             a.w * b.v.y - a.v.x * b.v.z + a.v.y * b.w + a.v.z * b.v.x,
             a.w * b.v.z + a.v.x * b.v.y - a.v.y * b.v.x + a.v.z * b.w},
            a.w * b.w - a.v.x * b.v.x - a.v.y * b.v.y - a.v.z * b.v.z};
}
Quat inverse(const Quat& q) { return {{-q.v.x, -q.v.y, -q.v.z}, q.w}; } // unitario
Vec3 rotate(const Quat& q, const Vec3& v) { return mul(mul(q, Quat{v, 0}), inverse(q)).v; }

// Estado
bool g_accel_on = false, g_gyro_on = false;
bool g_pad_sensors = false;
Vec3 g_accel{0, -1, 0};  // quieta y plana: los mismos ejes que usa Citra para la 3DS
Vec3 g_gyro{};

bool g_tilting = false;
int g_origin_x = 0, g_origin_y = 0;
float g_dir_x = 0, g_dir_y = 0, g_angle = 0;
Quat g_q, g_old_q;

bool RETRO_CALLCONV set_sensor_state(unsigned port, retro_sensor_action action, unsigned) {
    if (port != 0) return false;
    switch (action) {
    case RETRO_SENSOR_ACCELEROMETER_ENABLE: g_accel_on = true; return true;
    case RETRO_SENSOR_ACCELEROMETER_DISABLE: g_accel_on = false; return true;
    case RETRO_SENSOR_GYROSCOPE_ENABLE: g_gyro_on = true; return true;
    case RETRO_SENSOR_GYROSCOPE_DISABLE: g_gyro_on = false; return true;
    default: return false;
    }
}

float RETRO_CALLCONV get_sensor_input(unsigned port, unsigned id) {
    if (port != 0) return 0.0f;
    switch (id) {
    case RETRO_SENSOR_ACCELEROMETER_X: return g_accel.x;
    case RETRO_SENSOR_ACCELEROMETER_Y: return g_accel.y;
    case RETRO_SENSOR_ACCELEROMETER_Z: return g_accel.z;
    case RETRO_SENSOR_GYROSCOPE_X: return g_gyro.x;
    case RETRO_SENSOR_GYROSCOPE_Y: return g_gyro.y;
    case RETRO_SENSOR_GYROSCOPE_Z: return g_gyro.z;
    default: return 0.0f;
    }
}

const retro_sensor_interface kIface = {set_sensor_state, get_sensor_input};

// Ratón: la misma cuenta que el "motion emu" de Citra (inclinar y volver).
void update_mouse() {
    g_old_q = g_q;
    float len = std::sqrt(g_dir_x * g_dir_x + g_dir_y * g_dir_y);
    if (len > 0 && g_angle > 0) {
        Vec3 axis{-g_dir_y / len, 0, g_dir_x / len};
        float s = std::sin(g_angle / 2);
        g_q = {{axis.x * s, axis.y * s, axis.z * s}, std::cos(g_angle / 2)};
    } else {
        g_q = {};
    }
    Quat inv = inverse(g_q);
    Vec3 gravity = rotate(inv, {0, -1, 0});
    Quat d{{g_q.v.x - g_old_q.v.x, g_q.v.y - g_old_q.v.y, g_q.v.z - g_old_q.v.z}, g_q.w - g_old_q.w};
    Vec3 rate = mul(d, inv).v;
    rate = {rate.x * 2 * kFrameRate, rate.y * 2 * kFrameRate, rate.z * 2 * kFrameRate};
    rate = rotate(inv, rate);
    g_accel = gravity;   // Citra entrega estos vectores tal cual a la 3DS emulada
    g_gyro = rate;
}

} // namespace

const retro_sensor_interface* iface() { return &kIface; }

void update(SDL_GameController* pad) {
    // El mando manda salvo mientras se arrastra con el ratón.
    g_pad_sensors = false;
    if (pad && !g_tilting && (g_accel_on || g_gyro_on)) {
        bool has_accel = SDL_GameControllerHasSensor(pad, SDL_SENSOR_ACCEL);
        bool has_gyro = SDL_GameControllerHasSensor(pad, SDL_SENSOR_GYRO);
        if (has_accel && has_gyro) {
            if (!SDL_GameControllerIsSensorEnabled(pad, SDL_SENSOR_ACCEL)) SDL_GameControllerSetSensorEnabled(pad, SDL_SENSOR_ACCEL, SDL_TRUE);
            if (!SDL_GameControllerIsSensorEnabled(pad, SDL_SENSOR_GYRO)) SDL_GameControllerSetSensorEnabled(pad, SDL_SENSOR_GYRO, SDL_TRUE);
            float a[3] = {}, g[3] = {};
            if (SDL_GameControllerGetSensorData(pad, SDL_SENSOR_ACCEL, a, 3) == 0 &&
                SDL_GameControllerGetSensorData(pad, SDL_SENSOR_GYRO, g, 3) == 0) {
                // Misma conversión que Azahar para los mandos SDL (giro en rad/s).
                g_accel = {a[0] / SDL_STANDARD_GRAVITY, -a[1] / SDL_STANDARD_GRAVITY, a[2] / SDL_STANDARD_GRAVITY};
                g_gyro = {-g[0], g[1], -g[2]};
                g_pad_sensors = true;
                return;
            }
        }
    }
    update_mouse();
}

bool pad_has_sensors() { return g_pad_sensors; }

void begin_tilt(int x, int y) {
    g_origin_x = x;
    g_origin_y = y;
    g_dir_x = g_dir_y = g_angle = 0;
    g_tilting = true;
}

void tilt(int x, int y) {
    if (!g_tilting) return;
    float dx = float(x - g_origin_x), dy = float(y - g_origin_y);
    float len = std::sqrt(dx * dx + dy * dy);
    g_dir_x = dx;
    g_dir_y = dy;
    g_angle = std::clamp(len * kSensitivity, 0.0f, kMaxTilt);
}

void end_tilt() {
    g_tilting = false;
    g_angle = 0;
}

bool tilting() { return g_tilting; }

} // namespace Motion
