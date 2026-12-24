#include "library.h"

#include <SDL.h>

#include <algorithm>
#include <cctype>
#include <cstring>
#include <fstream>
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

std::string installed_id(const std::string& path) {
    const fs::path p = to_path(path), content = p.parent_path(), low = content.parent_path(), high = low.parent_path();
    auto hex8 = [](const std::string& s) {
        return s.size() == 8 && std::all_of(s.begin(), s.end(), [](unsigned char c) { return std::isxdigit(c) != 0; });
    };
    const std::string l = lower(to_utf8(low.filename())), h = lower(to_utf8(high.filename()));
    if (extension_of(path) != "app" || lower(to_utf8(content.filename())) != "content" || !hex8(l) || !hex8(h) ||
        lower(to_utf8(high.parent_path().filename())) != "title")
        return "";
    std::string id = h + l;
    for (char& c : id) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return id;
}

std::string game_stem(const std::string& path) {
    const std::string id = installed_id(path);
    return id.empty() ? to_utf8(to_path(path).stem()) : "3DS " + id;
}

namespace {

struct Tmd {
    int version = -1;
    struct Content { std::string file; int index; };
    std::vector<Content> contents;
};

// Lista de contenidos de un título instalado. Vale el .tmd de número más alto, como en Azahar.
Tmd read_tmd(const fs::path& dir) {
    std::error_code ec;
    fs::path tmd;
    for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec))
        if (extension_of(to_utf8(it->path())) == "tmd" && (tmd.empty() || it->path().filename() > tmd.filename())) tmd = it->path();
    if (tmd.empty()) return {};
    std::ifstream in(tmd, std::ios::binary);
    std::vector<unsigned char> d((std::istreambuf_iterator<char>(in)), {});
    if (d.size() < 4) return {};
    // Tamaño de la firma (con relleno) según su tipo: RSA-4096, RSA-2048 o ECDSA.
    const int type = d[3] % 3;
    const size_t head = type == 0 ? 0x240 : type == 1 ? 0x140 : 0x80;
    if (d.size() < head + 0x9C4) return {};
    Tmd out;
    out.version = d[head + 0x9C] << 8 | d[head + 0x9D];
    const int count = d[head + 0x9E] << 8 | d[head + 0x9F];
    for (int i = 0; i < count; ++i) {
        const size_t o = head + 0x9C4 + size_t(i) * 0x30;
        if (o + 0x30 > d.size()) break;
        char name[16];
        std::snprintf(name, sizeof(name), "%02x%02x%02x%02x.app", d[o], d[o + 1], d[o + 2], d[o + 3]);
        out.contents.push_back({name, d[o + 4] << 8 | d[o + 5]});
    }
    return out;
}

fs::path titles_dir(const std::string& save_dir) {
    const std::string zeros(32, '0');
    return to_path(save_dir) / "Azahar" / "sdmc" / "Nintendo 3DS" / zeros / zeros / "title";
}

// El programa principal es el contenido número 0.
fs::path main_content(const fs::path& dir) {
    std::error_code ec;
    for (const auto& c : read_tmd(dir).contents)
        if (c.index == 0) return fs::exists(dir / c.file, ec) ? dir / c.file : fs::path{};
    return {};
}

} // namespace

InstalledTitle installed_title(const std::string& save_dir, unsigned long long title_id, TitleKind kind) {
    if (title_id >> 32 != unsigned(TitleKind::Game)) return {};
    char high[16], low[16];
    std::snprintf(high, sizeof(high), "%08x", unsigned(kind));
    std::snprintf(low, sizeof(low), "%08x", unsigned(title_id & 0xFFFFFFFFu));
    const fs::path dir = titles_dir(save_dir) / high / low / "content";
    const Tmd tmd = read_tmd(dir);
    InstalledTitle out;
    std::error_code ec;
    bool any = false;
    for (const auto& c : tmd.contents) {
        // Los DLC guardan sus contenidos en subcarpetas numeradas (00000000, 00000001…).
        bool here = fs::exists(dir / c.file, ec);
        if (!here && kind == TitleKind::Dlc)
            for (fs::directory_iterator it(dir, ec), end; !here && !ec && it != end; it.increment(ec)) {
                std::error_code sub;
                here = it->is_directory(sub) && fs::exists(it->path() / c.file, sub);
            }
        any = any || here;
        if (c.index == 0) continue;
        ++out.total;
        out.contents += here ? 1 : 0;
    }
    if (any) out.version = tmd.version; // solo el .tmd, sin archivos: desinstalado o a medias
    return out;
}

std::string version_text_3ds(int version) {
    char text[40];
    std::snprintf(text, sizeof(text), "%d.%d.%d (v%d)", version >> 10, version >> 4 & 0x3F, version & 0xF, version);
    return text;
}

std::vector<GameEntry> scan_installed(const std::string& save_dir, const std::vector<CoreInfo>& cores) {
    std::vector<GameEntry> games;
    const int core = core_for_file(cores, "x.app");
    if (core < 0) return games;
    // 00040000 = juegos y programas; las actualizaciones (0004000e) y los DLC (0004008c) no se abren solos.
    const fs::path root = titles_dir(save_dir) / "00040000";
    std::error_code ec;
    for (fs::directory_iterator it(root, ec), end; !ec && it != end; it.increment(ec)) {
        fs::path app = main_content(it->path() / "content");
        if (app.empty()) continue;
        app.make_preferred();
        const std::string path = to_utf8(app);
        games.push_back({path, game_stem(path), core});
    }
    return games;
}

std::string title_from_path(const std::string& path) { return title_from_file(to_path(path)); }
