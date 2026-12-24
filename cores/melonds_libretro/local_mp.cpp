// Multijugador local de DS entre varias ventanas de MaxDs+ en el mismo PC.
//
// Cada ventana es un proceso con su propia consola (jugador 1..4). Las consolas se pasan los
// paquetes de la "conexión inalámbrica" por memoria compartida de Windows, igual que hacía
// melonDS 0.9.5 con varias instancias (src/net/LocalMP.cpp de melonDS, GPLv3, adaptado a
// procesos separados): una cola circular de paquetes, otra de respuestas, un mutex con nombre
// y un semáforo por jugador para despertar al que tiene paquetes nuevos.

// Con móviles u otros PC de la red Wi-Fi se usa lan_mp.cpp en su lugar.

#include "local_mp.h"
#include "lan_mp.h"

#include <cstdio>
#include <cstring>

#ifdef _WIN32
#include <windows.h>
#endif

namespace {

constexpr uint32_t kPacketQueueSize = 0x10000;
constexpr uint32_t kReplyQueueSize = 0x10000;
constexpr int kMaxFrameSize = 0x948;
constexpr int kRecvTimeoutMs = 25;
constexpr uint32_t kMagic = 0x4946494E;

struct PacketHeader {
    uint32_t magic;
    uint32_t sender;
    uint32_t type;      // 0 = normal, 1 = CMD, 2 = respuesta (| aid << 16), 3 = ack
    uint32_t length;
    uint64_t timestamp;
};

// Lo que vive en la memoria compartida.
struct Shared {
    uint16_t connected;          // jugadores con la conexión inalámbrica activa
    uint16_t host;               // quién mandó el último CMD
    uint16_t reply_mask;
    uint16_t pad;
    uint32_t packet_write;
    uint32_t reply_write;
    uint8_t packets[kPacketQueueSize];
    uint8_t replies[kReplyQueueSize];
};

#ifdef _WIN32
HANDLE map_handle = nullptr, lock_handle = nullptr;
HANDLE sems[2][LocalMP::kMaxPlayers] = {}; // [0] = paquetes, [1] = respuestas
Shared* shm = nullptr;
#endif
int me = -1;                 // 0..3
uint32_t packet_read = 0, reply_read = 0;
int last_host = -1;
bool lan = false;            // en una partida por Wi-Fi

struct Lock {
#ifdef _WIN32
    Lock() { WaitForSingleObject(lock_handle, INFINITE); }
    ~Lock() { ReleaseMutex(lock_handle); }
#endif
};

#ifdef _WIN32
void sem_reset(HANDLE s) { while (WaitForSingleObject(s, 0) == WAIT_OBJECT_0) {} }
bool sem_wait(HANDLE s, int ms) { return WaitForSingleObject(s, DWORD(ms)) == WAIT_OBJECT_0; }
void sem_post(HANDLE s) { ReleaseSemaphore(s, 1, nullptr); }
#endif

void fifo_read(int fifo, void* buf, uint32_t len) {
    uint8_t* data = fifo == 0 ? shm->packets : shm->replies;
    uint32_t size = fifo == 0 ? kPacketQueueSize : kReplyQueueSize;
    uint32_t& off = fifo == 0 ? packet_read : reply_read;
    if (off + len >= size) {
        uint32_t part = size - off;
        std::memcpy(buf, data + off, part);
        std::memcpy(static_cast<uint8_t*>(buf) + part, data, len - part);
        off = len - part;
    } else {
        std::memcpy(buf, data + off, len);
        off += len;
    }
}

void fifo_write(int fifo, const void* buf, uint32_t len) {
    uint8_t* data = fifo == 0 ? shm->packets : shm->replies;
    uint32_t size = fifo == 0 ? kPacketQueueSize : kReplyQueueSize;
    uint32_t& off = fifo == 0 ? shm->packet_write : shm->reply_write;
    if (off + len >= size) {
        uint32_t part = size - off;
        std::memcpy(data + off, buf, part);
        std::memcpy(data, static_cast<const uint8_t*>(buf) + part, len - part);
        off = len - part;
    } else {
        std::memcpy(data + off, buf, len);
        off += len;
    }
}

int send_generic(uint32_t type, const uint8_t* packet, int len, uint64_t timestamp) {
    if (!shm) return 0;
    if (len > kMaxFrameSize) return 0;
    uint16_t mask;
    uint16_t host;
    {
        Lock lock;
        mask = shm->connected;
        PacketHeader h{kMagic, uint32_t(me), type, uint32_t(len), timestamp};
        int fifo = (type & 0xFFFF) == 2 ? 1 : 0;
        fifo_write(fifo, &h, sizeof(h));
        if (len) fifo_write(fifo, packet, uint32_t(len));
        if ((type & 0xFFFF) == 1) {
            shm->host = uint16_t(me);
            shm->reply_mask = 0;
            reply_read = shm->reply_write;
            sem_reset(sems[1][me]);
        } else if ((type & 0xFFFF) == 2) {
            shm->reply_mask |= uint16_t(1 << me);
        }
        host = shm->host;
    }
    if ((type & 0xFFFF) == 2) {
        if (host < LocalMP::kMaxPlayers) sem_post(sems[1][host]);
    } else {
        for (int i = 0; i < LocalMP::kMaxPlayers; ++i)
            if (mask & (1 << i)) sem_post(sems[0][i]);
    }
    return len;
}

int recv_generic(uint8_t* packet, bool block, uint64_t* timestamp) {
    if (!shm) return 0;
    for (;;) {
        if (!sem_wait(sems[0][me], block ? kRecvTimeoutMs : 0)) return 0;
        Lock lock;
        PacketHeader h{};
        fifo_read(0, &h, sizeof(h));
        if (h.magic != kMagic) { // la cola se desbordó: se empieza de nuevo
            packet_read = shm->packet_write;
            sem_reset(sems[0][me]);
            return 0;
        }
        if (int(h.sender) == me) { // paquete propio: se salta
            packet_read = (packet_read + h.length) % kPacketQueueSize;
            continue;
        }
        if (h.length) {
            fifo_read(0, packet, h.length);
            if (h.type == 1) last_host = int(h.sender);
        }
        if (timestamp) *timestamp = h.timestamp;
        return int(h.length);
    }
}

} // namespace

namespace LocalMP {

bool init(int player) {
    lan = Lan::ready();
    if (lan) return true;
#ifdef _WIN32
    if (shm) return true;
    if (player < 1 || player > kMaxPlayers) return false;
    me = player - 1;
    map_handle = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, sizeof(Shared),
                                    L"Local\\MaxDs_DS_inalambrico");
    if (!map_handle) return false;
    bool fresh = GetLastError() != ERROR_ALREADY_EXISTS;
    shm = static_cast<Shared*>(MapViewOfFile(map_handle, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(Shared)));
    lock_handle = CreateMutexW(nullptr, FALSE, L"Local\\MaxDs_DS_inalambrico_cerrojo");
    if (!shm || !lock_handle) { shutdown(); return false; }
    for (int k = 0; k < 2; ++k)
        for (int i = 0; i < kMaxPlayers; ++i) {
            wchar_t name[64];
            swprintf(name, 64, L"Local\\MaxDs_DS_inalambrico_%d_%d", k, i);
            sems[k][i] = CreateSemaphoreW(nullptr, 0, 0x7FFFFFFF, name);
            if (!sems[k][i]) { shutdown(); return false; }
        }
    if (fresh) { Lock lock; std::memset(shm, 0, sizeof(Shared)); } // (Windows ya la da a cero)
    return true;
#else
    (void)player;
    return false;
#endif
}

void shutdown() {
    if (lan) Lan::end();
    Lan::leave();
    lan = false;
#ifdef _WIN32
    if (shm) end();
    for (auto& row : sems)
        for (HANDLE& s : row) { if (s) CloseHandle(s); s = nullptr; }
    if (shm) UnmapViewOfFile(shm);
    if (map_handle) CloseHandle(map_handle);
    if (lock_handle) CloseHandle(lock_handle);
    shm = nullptr;
    map_handle = lock_handle = nullptr;
#endif
    me = -1;
}

void begin() {
    if (lan) return Lan::begin();
    if (!shm) return;
    Lock lock;
    packet_read = shm->packet_write;
    reply_read = shm->reply_write;
    sem_reset(sems[0][me]);
    sem_reset(sems[1][me]);
    shm->connected |= uint16_t(1 << me);
}

void end() {
    if (lan) return Lan::end();
    if (!shm) return;
    Lock lock;
    shm->connected &= uint16_t(~(1 << me));
}

void new_frame() { if (lan) Lan::new_frame(); }

int send_packet(uint8_t* data, int len, uint64_t ts) { return lan ? Lan::send_packet(data, len, ts) : send_generic(0, data, len, ts); }
int recv_packet(uint8_t* data, uint64_t* ts) { return lan ? Lan::recv_packet(data, ts) : recv_generic(data, false, ts); }
int send_cmd(uint8_t* data, int len, uint64_t ts) { return lan ? Lan::send_cmd(data, len, ts) : send_generic(1, data, len, ts); }
int send_reply(uint8_t* data, int len, uint64_t ts, uint16_t aid) {
    return lan ? Lan::send_reply(data, len, ts, aid) : send_generic(2 | (uint32_t(aid) << 16), data, len, ts);
}
int send_ack(uint8_t* data, int len, uint64_t ts) { return lan ? Lan::send_ack(data, len, ts) : send_generic(3, data, len, ts); }

int recv_host_packet(uint8_t* data, uint64_t* ts) {
    if (lan) return Lan::recv_host_packet(data, ts);
    if (!shm) return 0;
    if (last_host != -1 && !(shm->connected & (1 << last_host))) return -1; // el anfitrión se fue
    return recv_generic(data, true, ts);
}

uint16_t recv_replies(uint8_t* data, uint64_t ts, uint16_t aidmask) {
    if (lan) return Lan::recv_replies(data, ts, aidmask);
    if (!shm) return 0;
    uint16_t ret = 0;
    uint16_t mine = uint16_t(1 << me);
    uint16_t connected = shm->connected;
    if ((mine & connected) == connected) return 0; // no queda nadie más
    for (;;) {
        if (!sem_wait(sems[1][me], kRecvTimeoutMs)) return ret;
        Lock lock;
        PacketHeader h{};
        fifo_read(1, &h, sizeof(h));
        if (h.magic != kMagic) {
            reply_read = shm->reply_write;
            sem_reset(sems[1][me]);
            return 0;
        }
        if (int(h.sender) == me || h.timestamp < ts - 32) { // propio o viejo
            reply_read = (reply_read + h.length) % kReplyQueueSize;
            continue;
        }
        if (h.length) {
            uint32_t aid = h.type >> 16;
            if (aid >= 1 && aid <= 15) fifo_read(1, &data[(aid - 1) * 1024], h.length);
            else reply_read = (reply_read + h.length) % kReplyQueueSize;
            ret |= uint16_t(1 << aid);
        }
        mine |= uint16_t(1 << h.sender);
        if ((mine & connected) == connected || (ret & aidmask) == aidmask) return ret;
    }
}

int player() { return lan ? Lan::player() : me + 1; }

} // namespace LocalMP
