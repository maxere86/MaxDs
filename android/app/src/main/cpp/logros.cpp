#include "logros.h"

#include <android/log.h>

#include <cstdio>
#include <cstdlib>
#include <map>

#include "rc_client.h"
#include "rc_consoles.h"
#include "rc_hash.h"

#define LOG(...) __android_log_print(ANDROID_LOG_INFO, "larpds", __VA_ARGS__)

namespace {

struct Pending { rc_client_server_callback_t callback; void* data; };

Logros::Host host;
rc_client_t* client = nullptr;
std::string game_hash;
std::map<int, Pending> pending;
int next_id = 1; // no vuelve a empezar: una respuesta de otro juego no se confunde

std::string text(const char* s) { return s ? s : ""; }

uint32_t read_memory(uint32_t address, uint8_t* out, uint32_t count, rc_client_t*) {
    return host.read_memory(address, out, count);
}

void server_call(const rc_api_request_t* r, rc_client_server_callback_t callback, void* data, rc_client_t*) {
    int id = next_id++;
    pending[id] = {callback, data};
    host.request(id, r->url, text(r->post_data), text(r->content_type));
}

void on_event(const rc_client_event_t* e, rc_client_t* c) {
    switch (e->type) {
    case RC_CLIENT_EVENT_ACHIEVEMENT_TRIGGERED:
        host.notify(1, text(e->achievement->title), text(e->achievement->description), text(e->achievement->badge_url));
        break;
    case RC_CLIENT_EVENT_LEADERBOARD_SUBMITTED:
        host.notify(2, text(e->leaderboard->title), text(e->leaderboard->tracker_value), "");
        break;
    case RC_CLIENT_EVENT_GAME_COMPLETED: {
        const rc_client_game_t* game = rc_client_get_game_info(c);
        host.notify(3, game ? text(game->title) : "", "", game ? text(game->badge_url) : "");
        break;
    }
    case RC_CLIENT_EVENT_SERVER_ERROR:
        host.notify(4, "", text(e->server_error->error_message), "");
        break;
    }
}

void on_game(int result, const char* error, rc_client_t* c, void*) {
    if (result != RC_OK) {
        LOG("Logros: %s", text(error).c_str());
        if (result != RC_NO_GAME_LOADED) host.notify(4, "", text(error), "");
        return;
    }
    rc_client_user_game_summary_t s{};
    rc_client_get_user_game_summary(c, &s);
    const rc_client_game_t* game = rc_client_get_game_info(c);
    LOG("Logros: %s, %u de %u", game->title, s.num_unlocked_achievements, s.num_core_achievements);
    if (s.num_core_achievements)
        host.notify(0, text(game->title), std::to_string(s.num_unlocked_achievements) + "/" + std::to_string(s.num_core_achievements), text(game->badge_url));
}

void on_login(int result, const char* error, rc_client_t* c, void*) {
    if (result != RC_OK) {
        LOG("Logros: no se pudo entrar: %s", text(error).c_str());
        host.notify(4, "", text(error), "");
        return;
    }
    rc_client_begin_load_game(c, game_hash.c_str(), on_game, nullptr);
}

std::string quoted(const std::string& s) {
    std::string out = "\"";
    for (unsigned char c : s) {
        if (c == '"' || c == '\\') { out += '\\'; out += char(c); }
        else if (c < 0x20) { char b[8]; std::snprintf(b, sizeof b, "\\u%04x", c); out += b; }
        else out += char(c);
    }
    return out + '"';
}

} // namespace

namespace Logros {

std::string hash(const uint8_t* rom, size_t size) {
    char out[33] = "";
    return rc_hash_generate_from_buffer(out, RC_CONSOLE_NINTENDO_DS, rom, size) ? out : "";
}

void start(Host h, const std::string& rom_hash, const std::string& user, const std::string& token, const std::string& server) {
    stop();
    if (rom_hash.empty()) return;
    host = std::move(h);
    game_hash = rom_hash;
    client = rc_client_create(read_memory, server_call);
    rc_client_set_hardcore_enabled(client, 0);
    rc_client_set_event_handler(client, on_event);
    if (!server.empty()) rc_client_set_host(client, server.c_str());
    rc_client_begin_login_with_token(client, user.c_str(), token.c_str(), on_login, nullptr);
}

void stop() {
    pending.clear();
    if (client) rc_client_destroy(client);
    client = nullptr;
}

void frame() { if (client) rc_client_do_frame(client); }
void idle() { if (client) rc_client_idle(client); }
void reset() { if (client) rc_client_reset(client); }

void response(int id, int status, std::string body) {
    auto it = pending.find(id);
    if (!client || it == pending.end()) return;
    Pending p = it->second;
    pending.erase(it);
    rc_api_server_response_t r{};
    r.body = body.c_str();
    r.body_length = body.size();
    r.http_status_code = status > 0 ? status : RC_API_SERVER_RESPONSE_RETRYABLE_CLIENT_ERROR; // sin conexión: reintentar
    p.callback(&r, p.data);
}

std::string list() {
    if (!client || !rc_client_is_game_loaded(client)) return "[]";
    std::string out = "[";
    auto* l = rc_client_create_achievement_list(client, RC_CLIENT_ACHIEVEMENT_CATEGORY_CORE, RC_CLIENT_ACHIEVEMENT_LIST_GROUPING_LOCK_STATE);
    for (uint32_t b = 0; b < l->num_buckets; ++b)
        for (uint32_t i = 0; i < l->buckets[b].num_achievements; ++i) {
            const rc_client_achievement_t* a = l->buckets[b].achievements[i];
            bool done = a->unlocked != RC_CLIENT_ACHIEVEMENT_UNLOCKED_NONE;
            if (out.size() > 1) out += ',';
            out += "{\"t\":" + quoted(text(a->title)) + ",\"d\":" + quoted(text(a->description)) + ",\"p\":" + std::to_string(a->points) +
                   ",\"ok\":" + (done ? "true" : "false") + ",\"m\":" + quoted(done ? "" : a->measured_progress) +
                   ",\"i\":" + quoted(text(done ? a->badge_url : a->badge_locked_url)) + "}";
        }
    rc_client_destroy_achievement_list(l);
    return out + "]";
}

} // namespace Logros
