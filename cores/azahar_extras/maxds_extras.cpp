// ==== larpDs+: funciones extra de Azahar ====
// build_azahar.ps1 añade este archivo al final de src/citra_libretro/citra_libretro.cpp.
// MaxDs+ las busca con GetProcAddress; si no están (otro Azahar), esas opciones no aparecen.
#include "core/hle/kernel/kernel.h"
#include "core/hle/service/am/am.h"
#include "core/hle/service/nfc/nfc.h"
#include "core/hle/service/sm/sm.h"

#if defined(_WIN32)
#define MAXDS_EXPORT extern "C" __declspec(dllexport)
#else
#define MAXDS_EXPORT extern "C" __attribute__((visibility("default")))
#endif

// Instala un .cia (actualización, DLC o juego) en la NAND/SD emulada. Necesita un juego abierto
// (las carpetas del usuario se preparan al cargarlo). Devuelve Service::AM::InstallStatus:
// 0 bien, 1 no se pudo abrir, 2 no existe, 3 cancelado, 4 no válido, 5 cifrado.
MAXDS_EXPORT int maxds_install_cia(const char* path) {
    if (!path)
        return int(Service::AM::InstallStatus::ErrorInvalid);
    return int(Service::AM::InstallCIA(std::string(path)));
}

static std::shared_ptr<Service::NFC::Module::Interface> maxds_nfc() {
    auto& system = Core::System::GetInstance();
    if (!system.IsPoweredOn())
        return nullptr;
    return system.ServiceManager().GetService<Service::NFC::Module::Interface>("nfc:u");
}

// Pone un amiibo (archivo .bin/.amiibo de 540 bytes) sobre el lector. true si se pudo.
MAXDS_EXPORT bool maxds_load_amiibo(const char* path) {
    auto nfc = maxds_nfc();
    if (!nfc || !path)
        return false;
    std::scoped_lock lock{Core::System::GetInstance().Kernel().GetHLELock()};
    return nfc->LoadAmiibo(std::string(path));
}

MAXDS_EXPORT void maxds_remove_amiibo() {
    auto nfc = maxds_nfc();
    if (!nfc)
        return;
    std::scoped_lock lock{Core::System::GetInstance().Kernel().GetHLELock()};
    nfc->RemoveAmiibo();
}

// ---- Salas: el inalámbrico local de la 3DS por internet o red local (las mismas salas de Azahar).
// La red se enciende en retro_init (el servicio inalámbrico se engancha a ella al abrir el juego) y se
// apaga en retro_deinit: build_azahar.ps1 añade esas dos llamadas. Aquí no se conecta nada hasta que
// se crea una sala o se entra en una.
#include <algorithm>
#include <atomic>
#include <cstring>
#include <deque>
#include <mutex>
#include <string>
#include <thread>
#include "core/hle/service/cfg/cfg.h"
#include "network/network.h"
#include "network/room.h"
#include "network/room_member.h"

namespace {

struct MaxdsRooms {
    std::mutex lock;
    std::string info;               // sala y miembros, ya en texto
    std::deque<std::string> events; // chat, entradas, salidas y errores que faltan por leer
    std::thread joining;            // entrar puede tardar varios segundos
    std::atomic<bool> busy{false};
};
MaxdsRooms* maxds_rooms = nullptr;

// Los campos van separados por tabuladores y las entradas por saltos de línea.
std::string maxds_field(std::string text) {
    for (char& c : text)
        if (static_cast<unsigned char>(c) < 0x20)
            c = ' ';
    return text;
}

void maxds_event(std::string line) {
    std::scoped_lock guard{maxds_rooms->lock};
    if (maxds_rooms->events.size() < 200)
        maxds_rooms->events.push_back(std::move(line));
}

void maxds_wait_join() {
    if (maxds_rooms->joining.joinable())
        maxds_rooms->joining.join();
}

} // namespace

static void maxds_network_init() {
    if (maxds_rooms || !Network::Init())
        return;
    maxds_rooms = new MaxdsRooms;
    auto member = Network::GetRoomMember().lock();
    // Estos avisos llegan desde el hilo de la red.
    member->BindOnRoomInformationChanged([](const Network::RoomInformation& room) {
        std::string text = "sala\t" + maxds_field(room.name) + "\t" + std::to_string(room.member_slots) + "\n";
        if (auto me = Network::GetRoomMember().lock())
            for (const auto& m : me->GetMemberInformation())
                text += "miembro\t" + maxds_field(m.nickname) + "\t" + maxds_field(m.game_info.name) + "\n";
        std::scoped_lock guard{maxds_rooms->lock};
        maxds_rooms->info = std::move(text);
    });
    member->BindOnChatMessageRecieved([](const Network::ChatEntry& chat) {
        maxds_event("chat\t" + maxds_field(chat.nickname) + "\t" + maxds_field(chat.message));
    });
    member->BindOnStatusMessageReceived([](const Network::StatusMessageEntry& status) {
        maxds_event("aviso\t" + std::to_string(int(status.type)) + "\t" + maxds_field(status.nickname));
    });
    member->BindOnError([](const Network::RoomMember::Error& error) {
        maxds_event(std::string("error\t") + Network::GetErrorStr(error));
    });
}

MAXDS_EXPORT void maxds_room_leave() {
    if (!maxds_rooms)
        return;
    maxds_wait_join();
    if (auto member = Network::GetRoomMember().lock(); member && member->IsConnected())
        member->Leave();
    if (auto room = Network::GetRoom().lock(); room && room->GetState() == Network::Room::State::Open)
        room->Destroy();
    std::scoped_lock guard{maxds_rooms->lock};
    maxds_rooms->info.clear();
}

static void maxds_network_shutdown() {
    if (!maxds_rooms)
        return;
    maxds_room_leave();
    Network::Shutdown();
    delete maxds_rooms;
    maxds_rooms = nullptr;
}

// Entra en una sala. Necesita un juego abierto (la identidad de la consola). Vuelve enseguida: el
// resultado se ve en maxds_room_poll.
MAXDS_EXPORT bool maxds_room_join(const char* nickname, const char* address, int port, const char* password) {
    auto& system = Core::System::GetInstance();
    if (!maxds_rooms || maxds_rooms->busy || !system.IsPoweredOn() || !nickname || !address)
        return false;
    maxds_wait_join();
    const std::string console = Service::CFG::GetConsoleIdHash(system);
    const auto mac = Service::CFG::GetConsoleMacAddress(system);
    maxds_rooms->busy = true;
    maxds_rooms->joining = std::thread([=, nick = std::string(nickname), host = std::string(address),
                                        pass = std::string(password ? password : "")] {
        if (auto member = Network::GetRoomMember().lock())
            member->Join(nick, console, host.c_str(), static_cast<u16>(port), 0, mac, pass);
        maxds_rooms->busy = false;
    });
    return true;
}

// Crea una sala en este PC y entra en ella. false si el puerto está ocupado.
MAXDS_EXPORT bool maxds_room_host(const char* nickname, const char* name, int port, const char* password,
                                  int slots) {
    if (!maxds_rooms || maxds_rooms->busy || !Core::System::GetInstance().IsPoweredOn() || !name)
        return false;
    maxds_room_leave();
    auto room = Network::GetRoom().lock();
    if (!room || !room->Create(name, "", "", static_cast<u16>(port), password ? password : "",
                               static_cast<u32>(std::clamp(slots, 2, 16)), nickname ? nickname : "", "", 0,
                               std::make_unique<Network::VerifyUser::NullBackend>())) // sin cuentas
        return false;
    if (maxds_room_join(nickname, "127.0.0.1", port, password))
        return true;
    room->Destroy();
    return false;
}

MAXDS_EXPORT void maxds_room_say(const char* message) {
    if (!maxds_rooms || !message)
        return;
    if (auto member = Network::GetRoomMember().lock(); member && member->IsConnected())
        member->SendChatMessage(std::string(message).substr(0, Network::MaxMessageSize));
}

// Copia en `out` el estado, la sala, los miembros y lo ocurrido desde la última vez.
// Devuelve los bytes escritos; lo que no quepa queda para la siguiente llamada.
MAXDS_EXPORT int maxds_room_poll(char* out, int size) {
    if (!maxds_rooms || !out || size < 64)
        return 0;
    using State = Network::RoomMember::State;
    State state = State::Idle;
    if (auto member = Network::GetRoomMember().lock())
        state = member->GetState();
    const bool inside = state == State::Joined || state == State::Moderator;
    auto room = Network::GetRoom().lock();
    const bool hosting = room && room->GetState() == Network::Room::State::Open;
    std::string text = std::string("estado\t") +
                       (inside ? "dentro" : maxds_rooms->busy || state == State::Joining ? "entrando" : "fuera") +
                       "\t" + (hosting ? "1" : "0") + "\n";
    std::scoped_lock guard{maxds_rooms->lock};
    if (inside && text.size() + maxds_rooms->info.size() < static_cast<std::size_t>(size))
        text += maxds_rooms->info;
    while (!maxds_rooms->events.empty() &&
           text.size() + maxds_rooms->events.front().size() + 2 < static_cast<std::size_t>(size)) {
        text += maxds_rooms->events.front() + "\n";
        maxds_rooms->events.pop_front();
    }
    std::memcpy(out, text.c_str(), text.size() + 1);
    return static_cast<int>(text.size());
}
