// Internet de la DS: un "router" virtual (libslirp, incluido en melonDS) que pasa las conexiones
// del juego a la red del PC. No necesita permisos de administrador ni controladores.
//
// Basado en src/net/Net_Slirp.cpp de melonDS (GPLv3), adaptado a Visual Studio y al adaptador
// libretro. El DNS del servidor elegido va en el punto de acceso de la consola (ver
// setup_internet en libretro.cpp), como cuando se configura a mano en una DS real.
#include "internet.h"

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <poll.h>
#endif

#include <libslirp.h>

#include <algorithm>
#include <chrono>
#include <cstring>
#include <deque>
#include <vector>

namespace {

constexpr uint32_t kSubnet = 0x0A400000; // 10.64.0.0/24
constexpr size_t kMaxFrame = 1536;
constexpr size_t kMaxQueue = 256;

Slirp* slirp = nullptr;
std::deque<std::vector<uint8_t>> incoming;
std::vector<pollfd> polls;

in_addr address(uint32_t host_order) {
    in_addr a{};
    a.s_addr = htonl(host_order);
    return a;
}

slirp_ssize_t send_packet(const void* data, size_t length, void*) {
    // Si la consola no da abasto se tira: TCP lo vuelve a enviar.
    if (length <= kMaxFrame && incoming.size() < kMaxQueue) {
        auto* bytes = static_cast<const uint8_t*>(data);
        incoming.emplace_back(bytes, bytes + length);
    }
    return slirp_ssize_t(length);
}

int64_t clock_ns(void*) {
    using namespace std::chrono;
    return duration_cast<nanoseconds>(steady_clock::now().time_since_epoch()).count();
}

int add_poll(int fd, int events, void*) {
    pollfd p{};
    p.fd = fd;
    if (events & SLIRP_POLL_IN) p.events |= POLLRDNORM;
    if (events & SLIRP_POLL_OUT) p.events |= POLLWRNORM;
    polls.push_back(p);
    return int(polls.size()) - 1;
}

int poll_result(int index, void*) {
    if (index < 0 || index >= int(polls.size())) return 0;
    const short got = polls[size_t(index)].revents;
    int events = 0;
    if (got & POLLRDNORM) events |= SLIRP_POLL_IN;
    if (got & POLLWRNORM) events |= SLIRP_POLL_OUT;
    if (got & POLLERR) events |= SLIRP_POLL_ERR;
    if (got & POLLHUP) events |= SLIRP_POLL_HUP;
    return events;
}

const SlirpCb* callbacks() {
    static const SlirpCb cb = [] {
        SlirpCb c{};
        c.send_packet = send_packet;
        c.guest_error = [](const char*, void*) {};
        c.clock_get_ns = clock_ns;
        c.timer_new = [](SlirpTimerCb, void*, void*) -> void* { return nullptr; }; // solo para IPv6
        c.timer_free = [](void*, void*) {};
        c.timer_mod = [](void*, int64_t, void*) {};
        c.register_poll_fd = [](int, void*) {};
        c.unregister_poll_fd = [](int, void*) {};
        c.notify = [](void*) {};
        return c;
    }();
    return &cb;
}

void pump() {
    polls.clear();
    uint32_t timeout = 0;
    slirp_pollfds_fill(slirp, &timeout, add_poll, nullptr);
    int result = 0;
    if (!polls.empty()) { // WSAPoll con la lista vacía da error
#ifdef _WIN32
        result = WSAPoll(polls.data(), ULONG(polls.size()), 0);
#else
        result = poll(polls.data(), nfds_t(polls.size()), 0);
#endif
    }
    slirp_pollfds_poll(slirp, result < 0, poll_result, nullptr);
}

} // namespace

namespace Internet {

bool start() {
    stop();
    SlirpConfig cfg{};
    cfg.version = 1;
    cfg.in_enabled = true;
    cfg.vnetwork = address(kSubnet);
    cfg.vnetmask = address(0xFFFFFF00);
    cfg.vhost = address(kSubnet | 0x01);
    cfg.vhostname = "larpDs";
    cfg.vdhcp_start = address(kSubnet | 0x10);
    cfg.vnameserver = address(kSubnet | 0x02);
    cfg.disable_host_loopback = true; // el juego no puede hablar con programas de este PC
    slirp = slirp_new(&cfg, callbacks(), nullptr);
    return slirp != nullptr;
}

void stop() {
    if (slirp) slirp_cleanup(slirp);
    slirp = nullptr;
    incoming.clear();
}

bool active() { return slirp != nullptr; }

int send(const uint8_t* frame, int length) {
    if (slirp && length > 0 && length <= 2048) slirp_input(slirp, frame, length);
    return length;
}

int receive(uint8_t* frame) {
    if (!slirp) return 0;
    pump();
    if (incoming.empty()) return 0;
    const std::vector<uint8_t> next = std::move(incoming.front());
    incoming.pop_front();
    std::memcpy(frame, next.data(), next.size());
    return int(next.size());
}

} // namespace Internet
