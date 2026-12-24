#include "input.h"
#include "motion.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include "libretro.h"

namespace {

// Botón libretro de cada control (los del stick no son botones).
const int kRetroId[CtlCount] = {
    RETRO_DEVICE_ID_JOYPAD_UP,    RETRO_DEVICE_ID_JOYPAD_DOWN, RETRO_DEVICE_ID_JOYPAD_LEFT,
    RETRO_DEVICE_ID_JOYPAD_RIGHT, RETRO_DEVICE_ID_JOYPAD_A,    RETRO_DEVICE_ID_JOYPAD_B,
    RETRO_DEVICE_ID_JOYPAD_X,     RETRO_DEVICE_ID_JOYPAD_Y,    RETRO_DEVICE_ID_JOYPAD_L,
    RETRO_DEVICE_ID_JOYPAD_R,     RETRO_DEVICE_ID_JOYPAD_L2,   RETRO_DEVICE_ID_JOYPAD_R2,
    RETRO_DEVICE_ID_JOYPAD_START, RETRO_DEVICE_ID_JOYPAD_SELECT, -1, -1, -1, -1, -1, -1, -1, -1,
    RETRO_DEVICE_ID_JOYPAD_R3,
};

} // namespace

PadMap default_pad_map() {
    using namespace PadCode;
    // Disposición de Nintendo por posición: en un mando de Xbox, el botón de abajo (A) es la B.
    return {
        button(SDL_CONTROLLER_BUTTON_DPAD_UP),   button(SDL_CONTROLLER_BUTTON_DPAD_DOWN),
        button(SDL_CONTROLLER_BUTTON_DPAD_LEFT), button(SDL_CONTROLLER_BUTTON_DPAD_RIGHT),
        button(SDL_CONTROLLER_BUTTON_B),         button(SDL_CONTROLLER_BUTTON_A),
        button(SDL_CONTROLLER_BUTTON_Y),         button(SDL_CONTROLLER_BUTTON_X),
        button(SDL_CONTROLLER_BUTTON_LEFTSHOULDER), button(SDL_CONTROLLER_BUTTON_RIGHTSHOULDER),
        axis(SDL_CONTROLLER_AXIS_TRIGGERLEFT, false), axis(SDL_CONTROLLER_AXIS_TRIGGERRIGHT, false),
        button(SDL_CONTROLLER_BUTTON_START),     button(SDL_CONTROLLER_BUTTON_BACK),
        axis(SDL_CONTROLLER_AXIS_LEFTY, true),   axis(SDL_CONTROLLER_AXIS_LEFTY, false),
        axis(SDL_CONTROLLER_AXIS_LEFTX, true),   axis(SDL_CONTROLLER_AXIS_LEFTX, false),
        axis(SDL_CONTROLLER_AXIS_RIGHTY, true),  axis(SDL_CONTROLLER_AXIS_RIGHTY, false),
        axis(SDL_CONTROLLER_AXIS_RIGHTX, true),  axis(SDL_CONTROLLER_AXIS_RIGHTX, false),
        button(SDL_CONTROLLER_BUTTON_RIGHTSTICK),
    };
}

void Input::init() {
    // Sin ventana SDL: el mando debe leerse aunque la ventana activa sea de Qt.
    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
    if (SDL_WasInit(SDL_INIT_GAMECONTROLLER) == 0 && SDL_InitSubSystem(SDL_INIT_GAMECONTROLLER) != 0) {
        std::fprintf(stderr, "Mandos no disponibles: %s\n", SDL_GetError());
        return;
    }
    for (int i = 0; i < SDL_NumJoysticks() && !pad_; ++i) {
        if (SDL_IsGameController(i)) {
            pad_ = SDL_GameControllerOpen(i);
            if (pad_) std::printf("Mando: %s\n", SDL_GameControllerName(pad_));
        }
    }
}

void Input::shutdown() {
    if (pad_) { SDL_GameControllerClose(pad_); pad_ = nullptr; }
}

const char* Input::pad_name() const {
    const char* name = pad_ ? SDL_GameControllerName(pad_) : nullptr;
    return name ? name : "";
}

void Input::set_control(int control, bool down) {
    if (control >= 0 && control < CtlCount) keys_[control] = down;
}

void Input::release_all() {
    for (bool& b : keys_) b = false;
    mouse_down_ = false;
}

void Input::set_pointer(int x, int y, bool down) {
    mouse_x_ = x;
    mouse_y_ = y;
    mouse_down_ = down;
}

Input::PadPresses Input::poll_pad() {
    SDL_Event e;
    while (SDL_PollEvent(&e)) { // solo llegan eventos de mandos (no hay ventanas SDL)
        if (e.type == SDL_CONTROLLERDEVICEADDED && !pad_) {
            pad_ = SDL_GameControllerOpen(e.cdevice.which);
            if (pad_) std::printf("Mando conectado: %s\n", SDL_GameControllerName(pad_));
        } else if (e.type == SDL_CONTROLLERDEVICEREMOVED && pad_ &&
                   e.cdevice.which == SDL_JoystickInstanceID(SDL_GameControllerGetJoystick(pad_))) {
            SDL_GameControllerClose(pad_);
            pad_ = nullptr;
            std::printf("Mando desconectado\n");
        }
    }
    SDL_GameControllerUpdate();
    Motion::update(pad_);
    PadPresses p;
    if (!pad_) return p;
    using namespace PadCode;
    bool now[10] = {
        active(button(SDL_CONTROLLER_BUTTON_DPAD_UP)) || active(axis(SDL_CONTROLLER_AXIS_LEFTY, true)),
        active(button(SDL_CONTROLLER_BUTTON_DPAD_DOWN)) || active(axis(SDL_CONTROLLER_AXIS_LEFTY, false)),
        active(button(SDL_CONTROLLER_BUTTON_DPAD_LEFT)) || active(axis(SDL_CONTROLLER_AXIS_LEFTX, true)),
        active(button(SDL_CONTROLLER_BUTTON_DPAD_RIGHT)) || active(axis(SDL_CONTROLLER_AXIS_LEFTX, false)),
        active(button(SDL_CONTROLLER_BUTTON_A)),
        active(button(SDL_CONTROLLER_BUTTON_LEFTSHOULDER)),
        active(button(SDL_CONTROLLER_BUTTON_RIGHTSHOULDER)),
        active(button(SDL_CONTROLLER_BUTTON_B)),
        active(button(SDL_CONTROLLER_BUTTON_Y)),
        active(button(SDL_CONTROLLER_BUTTON_START)),
    };
    bool* out[10] = {&p.up, &p.down, &p.left, &p.right, &p.accept, &p.prev_tab, &p.next_tab, &p.back, &p.favorite, &p.menu};
    for (int i = 0; i < 10; ++i) {
        *out[i] = now[i] && !nav_prev_[i];
        nav_prev_[i] = now[i];
    }
    return p;
}

int Input::magnitude(int code) const {
    if (!pad_ || code < 0) return 0;
    if (!PadCode::is_axis(code)) {
        if (code >= SDL_CONTROLLER_BUTTON_MAX) return 0;
        return SDL_GameControllerGetButton(pad_, SDL_GameControllerButton(code)) ? 32767 : 0;
    }
    int a = (code - PadCode::kAxisBase) / 2;
    bool negative = (code - PadCode::kAxisBase) % 2 == 1;
    if (a >= SDL_CONTROLLER_AXIS_MAX) return 0;
    int v = SDL_GameControllerGetAxis(pad_, SDL_GameControllerAxis(a));
    v = negative ? -v : v;
    return std::clamp(v, 0, 32767);
}

int Input::game_magnitude(int code) const {
    if (std::find(suppressed_.begin(), suppressed_.end(), code) != suppressed_.end()) return 0;
    return magnitude(code);
}

std::vector<int> Input::active_codes() const {
    std::vector<int> out;
    if (!pad_) return out;
    for (int b = 0; b < SDL_CONTROLLER_BUTTON_MAX; ++b)
        if (active(b)) out.push_back(b);
    for (int a = 0; a < SDL_CONTROLLER_AXIS_MAX; ++a)
        for (bool neg : {false, true}) {
            int code = PadCode::axis(SDL_GameControllerAxis(a), neg);
            if (magnitude(code) >= 24000) out.push_back(code); // los sticks necesitan ir casi al tope
        }
    return out;
}

bool Input::control_down(int control) const {
    return keys_[control] || game_magnitude(pad_map_[control]) >= kActiveThreshold;
}

bool Input::joypad(unsigned id) const {
    for (int c = 0; c < CtlCount; ++c)
        if (kRetroId[c] == int(id) && control_down(c)) return true;
    return stick_dpad_ && stick_dpad(id);
}

// Stick -> cruceta en 8 direcciones: cada una ocupa 45 grados.
bool Input::stick_dpad(unsigned id) const {
    if (id < RETRO_DEVICE_ID_JOYPAD_UP || id > RETRO_DEVICE_ID_JOYPAD_RIGHT) return false;
    const double x = analog(RETRO_DEVICE_INDEX_ANALOG_LEFT, RETRO_DEVICE_ID_ANALOG_X);
    const double y = analog(RETRO_DEVICE_INDEX_ANALOG_LEFT, RETRO_DEVICE_ID_ANALOG_Y);
    const double length = std::hypot(x, y);
    if (length < 13000) return false; // un 40 % del recorrido
    const double edge = length * 0.3827; // sen 22,5 grados
    switch (id) {
    case RETRO_DEVICE_ID_JOYPAD_UP:   return y < -edge;
    case RETRO_DEVICE_ID_JOYPAD_DOWN: return y > edge;
    case RETRO_DEVICE_ID_JOYPAD_LEFT: return x < -edge;
    default:                          return x > edge;
    }
}

int16_t Input::analog(unsigned index, unsigned id) const {
    const bool right = index == RETRO_DEVICE_INDEX_ANALOG_RIGHT;
    if (!right && index != RETRO_DEVICE_INDEX_ANALOG_LEFT) return 0;
    if (right && (test_rx_ || test_ry_)) return static_cast<int16_t>(id == RETRO_DEVICE_ID_ANALOG_X ? test_rx_ : test_ry_);
    // Cada dirección: su tecla o la entrada asignada del mando.
    auto mag = [&](int c) { return keys_[c] ? 32767 : game_magnitude(pad_map_[c]); };
    const int first = right ? CtlCUp : CtlStickUp; // arriba, abajo, izquierda, derecha
    const double x = mag(first + 3) - mag(first + 2), y = mag(first + 1) - mag(first);
    double value = id == RETRO_DEVICE_ID_ANALOG_X ? x : y;
    const double dead = 32767.0 * std::clamp(right ? dead_right_ : dead_left_, 0, 90) / 100.0;
    if (dead > 0) { // circular; al salir de ella se empieza desde cero, sin salto
        const double length = std::hypot(x, y);
        if (length <= dead) return 0;
        value *= (length - dead) / (32767.0 - dead) * 32767.0 / length;
    }
    return static_cast<int16_t>(std::clamp(value, -32767.0, 32767.0));
}

int16_t Input::pointer(unsigned id, const ViewRect& vp) const {
    // Libretro: coordenadas de -0x7fff (izquierda/arriba) a 0x7fff (derecha/abajo).
    bool inside = vp.w > 0 && vp.h > 0 && mouse_x_ >= vp.x && mouse_x_ < vp.x + vp.w &&
                  mouse_y_ >= vp.y && mouse_y_ < vp.y + vp.h;
    switch (id) {
    case RETRO_DEVICE_ID_POINTER_X:
        return inside ? static_cast<int16_t>((mouse_x_ - vp.x) * 0xFFFE / vp.w - 0x7FFF) : -0x8000;
    case RETRO_DEVICE_ID_POINTER_Y:
        return inside ? static_cast<int16_t>((mouse_y_ - vp.y) * 0xFFFE / vp.h - 0x7FFF) : -0x8000;
    case RETRO_DEVICE_ID_POINTER_PRESSED:
        return inside && mouse_down_;
    case RETRO_DEVICE_ID_POINTER_IS_OFFSCREEN:
        return !inside;
    case RETRO_DEVICE_ID_POINTER_COUNT:
        return 1;
    default:
        return 0;
    }
}

int16_t Input::state(unsigned port, unsigned device, unsigned index, unsigned id,
                     const ViewRect& viewport) const {
    if (port != 0) return 0; // por ahora, un solo jugador
    switch (device) {
    case RETRO_DEVICE_JOYPAD:
        if (id == RETRO_DEVICE_ID_JOYPAD_MASK) {
            int16_t mask = 0;
            for (unsigned b = 0; b <= RETRO_DEVICE_ID_JOYPAD_R3; ++b)
                if (joypad(b)) mask |= static_cast<int16_t>(1 << b);
            return mask;
        }
        return joypad(id);
    case RETRO_DEVICE_ANALOG:  return analog(index, id);
    case RETRO_DEVICE_POINTER: return index == 0 ? pointer(id, viewport) : 0;
    default:                   return 0;
    }
}
