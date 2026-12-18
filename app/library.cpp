#include "library.h"

#include <SDL.h>

#include <algorithm>
#include <cctype>
#include <cstring>
#include <system_error>

#include "libretro.h"
#include "paths.h"

namespace fs = std::filesystem;

namespace {

std::string lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string extension_of(const std::string& path) {
    std::string ext = to_utf8(to_path(path).extension());
    if (!ext.empty() && ext[0] == '.') ext.erase(0, 1);
    return lower(ext);
}

std::string console_label(const std::string& core_name) {
    std::string n = lower(core_name);
    if (n.find("melon") != std::string::npos) return "DS";
    if (n.find("azahar") != std::string::npos || n.find("citra") != std::string::npos) return "3DS";
    return core_name;
}

// "Pokemon_Edicion_Platino-" -> "Pokemon Edicion Platino"
std::string title_from_file(const fs::path& p) {
    std::string t = to_utf8(p.stem());
    std::replace(t.begin(), t.end(), '_', ' ');
    while (!t.empty() && (t.back() == '-' || t.back() == ' ' || t.back() == '.')) t.pop_back();
    return t.empty() ? to_utf8(p.filename()) : t;
}

} // namespace

// ================================================================== Núcleos y juegos

std::vector<CoreInfo> discover_cores(const std::string& dir) {
    std::vector<CoreInfo> cores;
    std::error_code ec;
    for (const auto& entry : fs::directory_iterator(to_path(dir), ec)) {
        if (!entry.is_regular_file(ec) || lower(to_utf8(entry.path().extension())) != ".dll") continue;
        std::string path = to_utf8(entry.path());
        void* handle = SDL_LoadObject(path.c_str());
        if (!handle) continue;
        auto get_info = reinterpret_cast<void (*)(retro_system_info*)>(SDL_LoadFunction(handle, "retro_get_system_info"));
        auto api_version = reinterpret_cast<unsigned (*)()>(SDL_LoadFunction(handle, "retro_api_version"));
        if (get_info && api_version && api_version() == RETRO_API_VERSION) {
            retro_system_info sys{};
            get_info(&sys);
            CoreInfo info;
            info.path = path;
            info.name = sys.library_name ? sys.library_name : to_utf8(entry.path().stem());
            info.console = console_label(info.name);
            std::string exts = sys.valid_extensions ? lower(sys.valid_extensions) : "";
            size_t start = 0;
            while (start <= exts.size()) {
                size_t bar = exts.find('|', start);
                std::string e = exts.substr(start, bar == std::string::npos ? std::string::npos : bar - start);
                if (!e.empty()) info.extensions.push_back(e);
                if (bar == std::string::npos) break;
                start = bar + 1;
            }
            // Los núcleos que no aceptan juegos (como el de prueba) no se ofrecen en la biblioteca.
            if (!info.extensions.empty()) cores.push_back(std::move(info));
        }
        SDL_UnloadObject(handle);
    }
    std::sort(cores.begin(), cores.end(), [](const CoreInfo& a, const CoreInfo& b) { return a.console < b.console; });
    return cores;
}

int core_for_file(const std::vector<CoreInfo>& cores, const std::string& path) {
    std::string ext = extension_of(path);
    if (ext.empty()) return -1;
    for (size_t i = 0; i < cores.size(); ++i)
        if (std::find(cores[i].extensions.begin(), cores[i].extensions.end(), ext) != cores[i].extensions.end())
            return static_cast<int>(i);
    return -1;
}

std::vector<GameEntry> scan_games(const std::string& folder, const std::vector<CoreInfo>& cores,
                                  const std::function<int(const std::string&)>& other) {
    std::vector<GameEntry> games;
    if (folder.empty()) return games;
    std::error_code ec;
    fs::recursive_directory_iterator it(to_path(folder), fs::directory_options::skip_permission_denied, ec), end;
    for (; !ec && it != end; it.increment(ec)) {
        if (it.depth() >= 3) it.disable_recursion_pending();
        std::error_code fec;
        if (!it->is_regular_file(fec)) continue;
        std::string path = to_utf8(it->path());
        int core = core_for_file(cores, path);
        if (core < 0 && other) core = other(path);
        if (core < 0) continue;
        games.push_back({path, title_from_file(it->path()), core});
    }
    std::sort(games.begin(), games.end(), [](const GameEntry& a, const GameEntry& b) {
        return lower(a.title) < lower(b.title);
    });
    return games;
}

std::string title_from_path(const std::string& path) { return title_from_file(to_path(path)); }
