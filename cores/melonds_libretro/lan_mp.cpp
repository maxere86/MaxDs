// Juego inalámbrico de DS entre móviles y PC de la misma red Wi-Fi (o del punto de acceso de un móvil).
// Entre ventanas del mismo PC lo hace local_mp.cpp con memoria compartida; aquí las consolas se pasan los mismos
// paquetes por UDP. El reparto en paquetes, respuestas y tiempos sigue el de melonDS (src/net/LocalMP.cpp y LAN.cpp).
//
// Uno crea la partida (jugador 0) y reparte la lista de jugadores; con ella todos se hablan directamente.
// Los avisos de "sigo aquí" llevan si la consola tiene lo inalámbrico encendido, así que da igual quién abra antes
// el juego o si se pierde algún paquete.
//
// La DS perdona pocos paquetes perdidos, así que los de la consola van numerados y por duplicado, y si una respuesta
// tarda, el anfitrión repite la pregunta y el otro repite lo que ya contestó.
//
// El móvil y el PC tienen que hablar igual: si cambia algún paquete, hay que cambiar kMagic (también en
// app/qt/lan_dialog.cpp, que busca las partidas) y actualizar los dos.

#include "lan_mp.h"

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <fcntl.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netinet/in.h>
#include <netinet/ip.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>
#endif
#ifdef __ANDROID__
#include <android/log.h>
#include <android/multinetwork.h>
#endif

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <condition_variable>
#include <cstring>
#include <deque>
#include <map>
#include <mutex>
#include <random>
#include <string>
#include <thread>
#include <vector>

#ifdef __ANDROID__
#define LOG(...) __android_log_print(ANDROID_LOG_INFO, "larpds", __VA_ARGS__)
#else
#define LOG(...) (std::fprintf(stderr, __VA_ARGS__), std::fputc('\n', stderr))
#endif

namespace {

using Lan::kMaxPlayers;

#ifdef _WIN32
constexpr int MSG_DONTWAIT = 0; // aquí el socket entero es de los que no esperan
int close(int s) { return closesocket(SOCKET(s)); }
int poll(pollfd* p, unsigned long n, int ms) { return WSAPoll(p, n, ms); }
#endif
template <class T> void set_option(int s, int level, int name, const T& v) {
    setsockopt(s, level, name, reinterpret_cast<const char*>(&v), sizeof v);
}

constexpr uint32_t kMagic = 0x3250444C;  // "LDP2": cambiarlo si cambia el formato
constexpr uint16_t kPort = 7073;
constexpr int kMaxFrame = 2048;          // lo que cabe en el RXBuffer de melonDS
constexpr int kMaxReply = 1024;          // y en cada hueco de MPClientReplies
constexpr int kReplyWaitMs = 150;         // melonDS espera 25, pero por Wi-Fi es mejor ir lento que perder la conexión
constexpr int kGoneWaitMs = 25;           // si el otro lleva varias preguntas sin contestar, no se le espera tanto
constexpr int kGoneAfter = 8;
constexpr int kRepeatMs = 25;            // cada cuánto se repite una pregunta sin contestar
constexpr int kFrameBudgetMs = 250;      // lo más que se espera a los demás en cada imagen: sin esto la app se congelaría
constexpr int64_t kSilentMs = 2000;      // sin noticias: se le da por apagado…
constexpr int64_t kLostMs = 10000;       // …y luego por ido
constexpr int64_t kPausedMs = 3000;      // con el juego parado este tiempo, se avisa de que ya no se responde

enum Kind : uint8_t { QUERY = 1, OFFER, JOIN, FULL, LIST, ALIVE, DATA, BYE };
enum State { NONE = 0, JOINING, READY, REFUSED, LOST };

#pragma pack(push, 1)
struct Head { uint32_t magic; uint32_t session; uint8_t kind; uint8_t from; };
struct Offer { Head h; uint8_t players, max; char name[32]; char game[64]; };
struct Join { Head h; uint32_t token; char name[32]; };
struct Entry { uint32_t token; uint32_t ip; uint16_t port; uint8_t used; uint8_t radio; char name[32]; };
struct List { Head h; Entry players[kMaxPlayers]; };
struct Alive { Head h; uint8_t radio; };
struct Data { Head h; uint32_t number; uint32_t type; uint64_t timestamp; uint16_t length; };
#pragma pack(pop)

struct Peer {
    bool used = false, radio = false;
    uint32_t token = 0;
    sockaddr_in at{};
    int64_t heard = 0;
    std::string name;
    uint32_t newest = 0;           // el paquete más nuevo que ha llegado…
    uint64_t seen = 0;             // …y cuáles de los 64 anteriores (para quitar los repetidos)
};
struct Packet { uint8_t sender; uint32_t number; uint32_t type; uint64_t timestamp; std::vector<uint8_t> data; };
struct Found { Offer offer; int64_t heard; };

std::mutex control;                // crear, unirse y cerrar, de uno en uno
std::mutex lock;                   // todo lo de abajo
std::condition_variable arrived;
std::thread& worker = *new std::thread; // sin destructor: el programa puede cerrarse a medias
int sock = -1;
bool stopping = false, searching = false;
State state = NONE;
int me = -1;                       // 0 = quien creó la partida
uint32_t session = 0, my_token = 0;
std::string my_name, my_game;
sockaddr_in host_at{};
int64_t joining_since = 0;
Peer peers[kMaxPlayers];
std::map<std::pair<uint32_t, uint16_t>, Found> found;

bool radio = false;                // la consola tiene lo inalámbrico encendido
int64_t last_frame = 0;
int budget = kFrameBudgetMs;
int last_host = -1;
int unanswered = 0;                // preguntas seguidas a las que nadie contestó
std::deque<Packet> packets, replies;
uint32_t number = 0;               // del último paquete enviado
std::vector<uint8_t> last_cmd, last_reply; // tal como se enviaron, por si hay que repetirlos
uint32_t last_heard_cmd = 0;       // la última pregunta que recogió el núcleo
uint32_t answered_cmd = 0;         // a qué pregunta contesta last_reply

int64_t now_ms() {
    using namespace std::chrono;
    return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}
template <size_t N> void put(char (&to)[N], const std::string& s) {
    size_t n = std::min(s.size(), N - 1);
    while (n < s.size() && n > 0 && (uint8_t(s[n]) & 0xC0) == 0x80) --n; // sin partir una letra
    std::memset(to, 0, N);
    std::memcpy(to, s.data(), n);
}
template <size_t N> std::string get(const char (&from)[N]) { // de la red: sin saltos ni tabuladores
    std::string s(from, strnlen(from, N));
    for (char& c : s) if (uint8_t(c) < 32) c = ' ';
    return s;
}
std::string text(uint32_t ip) { char b[INET_ADDRSTRLEN]{}; inet_ntop(AF_INET, &ip, b, sizeof b); return b; }

// Con el cerrojo echado a partir de aquí.
Head head(Kind k) { return {kMagic, session, k, uint8_t(std::max(me, 0))}; }
template <class T> void send_to(const T& packet, const sockaddr_in& at) {
    sendto(sock, reinterpret_cast<const char*>(&packet), sizeof packet, MSG_DONTWAIT, reinterpret_cast<const sockaddr*>(&at), sizeof at);
}
template <class T> void send_all(const T& packet) {
    for (int i = 0; i < kMaxPlayers; ++i) if (i != me && peers[i].used) send_to(packet, peers[i].at);
}
bool answering() { return radio && now_ms() - last_frame < kPausedMs; }
void send_alive() { send_all(Alive{head(ALIVE), uint8_t(answering())}); }
void send_list() {
    List l{head(LIST), {}};
    for (int i = 0; i < kMaxPlayers; ++i) {
        const Peer& p = peers[i];
        l.players[i] = {p.token, p.at.sin_addr.s_addr, p.at.sin_port, p.used, uint8_t(i == me ? answering() : p.radio), {}};
        put(l.players[i].name, p.name);
    }
    send_all(l);
}
bool on_air(int i) { return i != me && peers[i].used && peers[i].radio && now_ms() - peers[i].heard < kSilentMs; }
void transmit(const std::vector<uint8_t>& b, int only) { // only: a un solo jugador, o -1
    for (int i = 0; i < kMaxPlayers; ++i)
        if (i != me && peers[i].used && (only < 0 || i == only))
            sendto(sock, reinterpret_cast<const char*>(b.data()), int(b.size()), MSG_DONTWAIT, reinterpret_cast<const sockaddr*>(&peers[i].at), sizeof peers[i].at);
}
bool is_new(Peer& p, uint32_t n) {
    const int32_t ahead = int32_t(n - p.newest);
    if (ahead > 0) {
        p.seen = ahead < 64 ? p.seen << ahead | uint64_t(1) << (ahead - 1) : 0;
        p.newest = n;
        return true;
    }
    if (ahead == 0) return false;
    if (ahead < -64) return false;
    const uint64_t bit = uint64_t(1) << (-ahead - 1);
    if (p.seen & bit) return false;
    p.seen |= bit;
    return true;
}
void forget() {
    for (Peer& p : peers) p = {};
    last_cmd.clear();
    last_reply.clear();
    packets.clear();
    replies.clear();
    last_host = -1;
}

void send_query() {
    std::vector<uint32_t> targets{INADDR_BROADCAST};
#ifndef _WIN32 // en Windows busca el programa (lan_dialog.cpp): el núcleo aún no está abierto
    ifaddrs* list = nullptr;
    if (getifaddrs(&list) == 0) { // la de cada red: así también vale el móvil que comparte su conexión
        for (ifaddrs* i = list; i; i = i->ifa_next)
            if (i->ifa_addr && i->ifa_addr->sa_family == AF_INET && (i->ifa_flags & IFF_BROADCAST) && (i->ifa_flags & IFF_UP) && i->ifa_broadaddr)
                targets.push_back(reinterpret_cast<sockaddr_in*>(i->ifa_broadaddr)->sin_addr.s_addr);
        freeifaddrs(list);
    }
#endif
    Head q{kMagic, 0, QUERY, 0};
    for (uint32_t ip : targets) {
        sockaddr_in at{};
        at.sin_family = AF_INET;
        at.sin_port = htons(kPort);
        at.sin_addr.s_addr = ip;
        send_to(q, at);
    }
}

void on_packet(const uint8_t* b, size_t n, const sockaddr_in& from) {
    Head h;
    if (n < sizeof h) return;
    std::memcpy(&h, b, sizeof h);
    if (h.magic != kMagic) return;
    const int64_t now = now_ms();
    const bool hosting = state == READY && me == 0;

    if (h.kind == QUERY && hosting) {
        Offer o{head(OFFER), 0, kMaxPlayers, {}, {}};
        for (Peer& p : peers) o.players += p.used;
        put(o.name, my_name);
        put(o.game, my_game);
        send_to(o, from);
    } else if (h.kind == OFFER && searching && n >= sizeof(Offer)) {
        Offer o;
        std::memcpy(&o, b, sizeof o);
        if (found.size() < 32) found[{from.sin_addr.s_addr, from.sin_port}] = {o, now};
    } else if (h.kind == JOIN && hosting && n >= sizeof(Join)) {
        Join j;
        std::memcpy(&j, b, sizeof j);
        int slot = -1;
        for (int i = kMaxPlayers - 1; i > 0; --i) if (!peers[i].used) slot = i;
        for (int i = 1; i < kMaxPlayers; ++i) if (peers[i].used && peers[i].token == j.token) slot = i;
        if (slot < 0) { send_to(head(FULL), from); return; }
        if (!peers[slot].used) LOG("Cerca: entra el jugador %d", slot + 1);
        peers[slot] = {true, peers[slot].radio, j.token, from, now, get(j.name)};
        send_list();
    } else if (h.kind == FULL && state == JOINING) {
        state = REFUSED;
    } else if (h.kind == LIST && n >= sizeof(List) && h.from == 0 && (state == JOINING || (state == READY && me > 0 && h.session == session))) {
        List l;
        std::memcpy(&l, b, sizeof l);
        int mine = -1;
        for (int i = 1; i < kMaxPlayers; ++i) if (l.players[i].used && l.players[i].token == my_token) mine = i;
        if (mine < 0) { if (state == READY) { state = LOST; arrived.notify_all(); } return; }
        if (state == JOINING) LOG("Cerca: soy el jugador %d", mine + 1);
        session = h.session;
        me = mine;
        state = READY;
        for (int i = 0; i < kMaxPlayers; ++i) {
            Entry& e = l.players[i];
            Peer& p = peers[i];
            if (!e.used) { p = {}; continue; }
            if (p.token != e.token || !p.used) { p = {}; p.heard = now; }
            p.used = true;
            p.token = e.token;
            p.name = get(e.name);
            if (i == 0) { p.at = host_at; p.heard = now; p.radio = e.radio; } // la dirección que él no conoce es la suya
            else {
                p.at.sin_family = AF_INET;
                p.at.sin_addr.s_addr = e.ip;
                p.at.sin_port = e.port;
            }
        }
    } else if (state == READY && h.session == session && h.from < kMaxPlayers && h.from != me && peers[h.from].used) {
        Peer& p = peers[h.from];
        p.heard = now;
        if (h.kind == ALIVE && n >= sizeof(Alive)) {
            p.radio = b[offsetof(Alive, radio)];
        } else if (h.kind == BYE) {
            LOG("Cerca: se va el jugador %d", h.from + 1);
            p = {};
            if (h.from == 0) state = LOST; else if (me == 0) send_list();
            arrived.notify_all();
        } else if (h.kind == DATA && n >= sizeof(Data)) {
            Data d;
            std::memcpy(&d, b, sizeof d);
            if (d.length > kMaxFrame || n != sizeof d + d.length) return;
            p.radio = true;
            if (!radio) return;
            if (!is_new(p, d.number)) { // repetido: si es una pregunta ya contestada, es que la respuesta no llegó
                if (d.type == 1 && !last_reply.empty() && answered_cmd == d.number) transmit(last_reply, h.from);
                return;
            }
            auto& queue = (d.type & 0xFFFF) == 2 ? replies : packets;
            if (queue.size() >= 64) queue.pop_front(); // nadie los recoge (juego parado): solo valen los últimos
            queue.push_back({h.from, d.number, d.type, d.timestamp, {b + sizeof d, b + n}});
            arrived.notify_all();
        }
    }
}

void work() {
    std::vector<uint8_t> buffer(4096);
    int64_t beat = 0, query = 0;
    for (;;) {
        pollfd p{};
        p.fd = sock;
        p.events = POLLIN;
        poll(&p, 1, 50);
        std::lock_guard l(lock);
        if (stopping) return;
        for (int i = 0; i < 64; ++i) { // lo que haya llegado, de una vez
            sockaddr_in from{};
            socklen_t size = sizeof from;
            int n = int(recvfrom(sock, reinterpret_cast<char*>(buffer.data()), int(buffer.size()), MSG_DONTWAIT, reinterpret_cast<sockaddr*>(&from), &size));
            if (n < 0) break;
            on_packet(buffer.data(), size_t(n), from);
        }
        const int64_t now = now_ms();
        if (searching && now - query >= 1000) {
            query = now;
            send_query();
            for (auto i = found.begin(); i != found.end();) i = now - i->second.heard > 4000 ? found.erase(i) : std::next(i);
        }
        if (now - beat < 250) continue;
        beat = now;
        if (state == JOINING) {
            if (now - joining_since > 6000) { state = REFUSED; continue; }
            Join j{head(JOIN), my_token, {}};
            put(j.name, my_name);
            send_to(j, host_at);
        } else if (state == READY) {
            if (me == 0) {
                for (int i = 1; i < kMaxPlayers; ++i)
                    if (peers[i].used && now - peers[i].heard > kLostMs) { LOG("Cerca: se pierde al jugador %d", i + 1); peers[i] = {}; }
                send_list(); // hace también de aviso de que sigue aquí
            } else {
                if (now - peers[0].heard > kLostMs) { LOG("Cerca: se pierde la partida"); state = LOST; continue; }
                send_alive();
            }
        }
    }
}

bool open_socket(int64_t network, bool fixed_port) {
#ifdef _WIN32
    static const bool started = [] { WSADATA d; return WSAStartup(MAKEWORD(2, 2), &d) == 0; }();
    if (!started) return false;
    (void)network;
    sock = int(socket(AF_INET, SOCK_DGRAM, 0));
    if (sock < 0) return false;
    u_long no_wait = 1;
    ioctlsocket(sock, FIONBIO, &no_wait);
    // Sin esto, un aviso de "ahí no escucha nadie" haría fallar la lectura siguiente.
    BOOL no = FALSE;
    DWORD got = 0;
    WSAIoctl(sock, _WSAIOW(IOC_VENDOR, 12) /* SIO_UDP_CONNRESET */, &no, sizeof no, nullptr, 0, &got, nullptr, nullptr);
#else
    sock = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    if (sock < 0) return false;
#endif
#ifdef __ANDROID__
    if (network) android_setsocknetwork(net_handle_t(network), sock); // el Wi-Fi, aunque no tenga internet
#endif
    set_option(sock, SOL_SOCKET, SO_BROADCAST, int(1));
    set_option(sock, IPPROTO_IP, IP_TOS, int(0xB8)); // tráfico urgente (el que usan las llamadas)
    set_option(sock, SOL_SOCKET, SO_RCVBUF, int(1 << 18));
    sockaddr_in at{};
    at.sin_family = AF_INET;
    at.sin_addr.s_addr = htonl(INADDR_ANY);
    at.sin_port = htons(fixed_port ? kPort : 0);
    if (bind(sock, reinterpret_cast<sockaddr*>(&at), sizeof at) != 0) { close(sock); sock = -1; return false; }
    return true;
}

void close_all() { // con "control" cogido
    if (worker.joinable()) {
        {
            std::lock_guard l(lock);
            if (state == READY) { send_all(head(BYE)); send_all(head(BYE)); }
            stopping = true;
            arrived.notify_all();
        }
        worker.join();
    }
    std::lock_guard l(lock);
    if (sock >= 0) close(sock);
    sock = -1;
    stopping = searching = radio = false;
    state = NONE;
    me = -1;
    found.clear();
    forget();
}

bool start(int64_t network, bool host, const std::string& name, const std::string& game) {
    close_all();
    if (!open_socket(network, host)) return false;
    std::random_device random;
    my_token = random();
    session = host ? random() | 1 : 0;
    my_name = name;
    my_game = game;
    return true;
}

// Espera a que haya algo en la cola, sin pasarse de lo que queda para esta imagen.
bool wait_for(std::unique_lock<std::mutex>& l, std::deque<Packet>& queue, int ms) {
    if (!queue.empty()) return true;
    ms = std::min(ms, budget);
    if (ms <= 0) return false;
    const int64_t start = now_ms();
    arrived.wait_for(l, std::chrono::milliseconds(ms), [&] { return !queue.empty() || stopping || state != READY; });
    budget -= int(now_ms() - start);
    return !queue.empty();
}

int send_generic(uint32_t type, const uint8_t* data, int len, uint64_t timestamp) {
    std::lock_guard l(lock);
    if (state != READY || len < 0 || len > kMaxFrame) return 0;
    const uint32_t kind = type & 0xFFFF;
    if (kind == 1) replies.clear();
    Data d{head(DATA), ++number, type, timestamp, uint16_t(len)};
    std::vector<uint8_t> b(sizeof d + size_t(len));
    std::memcpy(b.data(), &d, sizeof d);
    if (len) std::memcpy(b.data() + sizeof d, data, size_t(len));
    const int only = kind == 2 ? last_host : -1;
    transmit(b, only);
    transmit(b, only);
    if (kind == 1) last_cmd = std::move(b);
    else if (kind == 2) { last_reply = std::move(b); answered_cmd = last_heard_cmd; }
    return len;
}

int recv_generic(uint8_t* out, int ms, uint64_t* timestamp) {
    std::unique_lock l(lock);
    if (state != READY || !wait_for(l, packets, ms)) return 0;
    Packet p = std::move(packets.front());
    packets.pop_front();
    if (p.type == 1) { last_host = p.sender; last_heard_cmd = p.number; }
    if (!p.data.empty()) std::memcpy(out, p.data.data(), p.data.size());
    if (timestamp) *timestamp = p.timestamp;
    return int(p.data.size());
}

} // namespace

// ------------------------------------------------------------------ Para el núcleo 
namespace Lan {

bool ready() { std::lock_guard l(lock); return state == READY; }
bool joining() { std::lock_guard l(lock); return state == JOINING; }
int player() { std::lock_guard l(lock); return state == READY ? me + 1 : 0; }

void begin() {
    std::lock_guard l(lock);
    if (state != READY) return;
    packets.clear();
    replies.clear();
    last_host = -1;
    unanswered = 0;
    radio = true;
    last_frame = now_ms();
    send_alive();
    send_alive();
}

void end() {
    std::lock_guard l(lock);
    if (!radio) return;
    radio = false;
    if (state == READY) { send_alive(); send_alive(); }
}

void new_frame() {
    std::lock_guard l(lock);
    last_frame = now_ms();
    budget = kFrameBudgetMs;
}

int send_packet(uint8_t* data, int len, uint64_t ts) { return send_generic(0, data, len, ts); }
int recv_packet(uint8_t* data, uint64_t* ts) { return recv_generic(data, 0, ts); }
int send_cmd(uint8_t* data, int len, uint64_t ts) { return send_generic(1, data, len, ts); }
int send_reply(uint8_t* data, int len, uint64_t ts, uint16_t aid) { return send_generic(2 | uint32_t(aid) << 16, data, len, ts); }
int send_ack(uint8_t* data, int len, uint64_t ts) { return send_generic(3, data, len, ts); }

int recv_host_packet(uint8_t* data, uint64_t* ts) {
    {
        std::lock_guard l(lock);
        if (last_host >= 0 && (state != READY || !on_air(last_host))) return -1; // el anfitrión se fue
    }
    return recv_generic(data, kReplyWaitMs, ts);
}

uint16_t recv_replies(uint8_t* data, uint64_t ts, uint16_t aidmask) {
    std::unique_lock l(lock);
    if (state != READY) return 0;
    uint16_t others = 0, answered = 0, ret = 0;
    for (int i = 0; i < kMaxPlayers; ++i) if (on_air(i)) others |= uint16_t(1 << i);
    if (!others) return 0;
    int left = unanswered < kGoneAfter ? kReplyWaitMs : kGoneWaitMs;
    for (;;) {
        if (!wait_for(l, replies, kRepeatMs)) {
            left -= kRepeatMs;
            if (left <= 0 || budget <= 0 || state != READY) break;
            transmit(last_cmd, -1);
            continue;
        }
        Packet p = std::move(replies.front());
        replies.pop_front();
        if (p.timestamp + 32 < ts) continue; // respuesta a algo anterior
        const uint32_t aid = p.type >> 16;
        if (!p.data.empty() && aid >= 1 && aid <= 15) {
            std::memcpy(&data[(aid - 1) * kMaxReply], p.data.data(), std::min<size_t>(p.data.size(), kMaxReply));
            ret |= uint16_t(1 << aid);
        }
        answered |= uint16_t(1 << p.sender);
        if ((answered & others) == others || (ret & aidmask) == aidmask) break;
    }
    unanswered = ret ? 0 : unanswered + 1;
    return ret;
}

// ------------------------------------------------------------------ Crear, buscar y unirse
bool create(int64_t network, const std::string& name, const std::string& game) {
    std::lock_guard c(control);
    if (!start(network, true, name, game)) return false;
    me = 0;
    peers[0].used = true;
    peers[0].token = my_token;
    peers[0].name = my_name;
    state = READY;
    worker = std::thread(work);
    return true;
}

bool search(int64_t network) {
    std::lock_guard c(control);
    if (!start(network, false, "", "")) return false;
    searching = true;
    worker = std::thread(work);
    return true;
}

bool join(int64_t network, std::string address, const std::string& name) {
    std::lock_guard c(control);
    int port = kPort;
    if (size_t i = address.find(':'); i != std::string::npos) { port = std::atoi(address.c_str() + i + 1); address.resize(i); }
    sockaddr_in at{};
    at.sin_family = AF_INET;
    at.sin_port = htons(uint16_t(port));
    if (port <= 0 || port > 65535 || inet_pton(AF_INET, address.c_str(), &at.sin_addr) != 1) return false;
    if (!start(network, false, name, "")) return false;
    host_at = at;
    joining_since = now_ms();
    state = JOINING;
    worker = std::thread(work);
    return true;
}

void leave() { std::lock_guard c(control); close_all(); }

std::string games() {
    std::lock_guard l(lock);
    std::string s;
    std::vector<uint32_t> seen; // la misma partida puede contestar desde dos redes
    for (auto& [at, f] : found) {
        if (std::find(seen.begin(), seen.end(), f.offer.h.session) != seen.end()) continue;
        seen.push_back(f.offer.h.session);
        s += text(at.first) + ":" + std::to_string(ntohs(at.second)) + "\t" + get(f.offer.name) + "\t" + get(f.offer.game) + "\t" +
             std::to_string(f.offer.players) + "\t" + std::to_string(f.offer.max) + "\n";
    }
    return s;
}

std::string status() {
    std::lock_guard l(lock);
    std::string s = std::to_string(state) + "\n";
    if (state == READY)
        for (int i = 0; i < kMaxPlayers; ++i) if (peers[i].used) s += (i == me ? "*" : " ") + peers[i].name + "\n";
    return s;
}

} // namespace Lan
