#include "i18n.h"

#include <filesystem>
#include <fstream>
#include <unordered_map>

namespace {

std::string utf8(const std::filesystem::path& p) {
    auto u = p.u8string();
    return std::string(u.begin(), u.end());
}

std::unordered_map<std::string, std::string> g_table;
std::string g_current = "es";

std::string unescape(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '\\' && i + 1 < s.size()) {
            char c = s[++i];
            out += c == 'n' ? '\n' : c == 't' ? '\t' : c;
        } else {
            out += s[i];
        }
    }
    return out;
}

std::filesystem::path language_file(const std::string& folder, const std::string& code) {
    return std::filesystem::u8path(folder) / std::filesystem::u8path(code + ".txt");
}

// Primera línea: "# nombre: English"
std::string read_name(const std::filesystem::path& file) {
    std::ifstream in(file, std::ios::binary);
    std::string line;
    while (std::getline(in, line)) {
        if (line.size() >= 3 && (unsigned char)line[0] == 0xEF) line.erase(0, 3); // BOM
        if (!line.empty() && line.back() == '\r') line.pop_back();
        const std::string key = "# nombre:";
        if (line.rfind(key, 0) == 0) {
            std::string name = line.substr(key.size());
            while (!name.empty() && name.front() == ' ') name.erase(0, 1);
            return name;
        }
        if (!line.empty() && line[0] != '#') break;
    }
    return utf8(file.stem());
}

} // namespace

namespace I18n {

std::vector<Language> available(const std::string& folder) {
    std::vector<Language> out{{"es", "Español"}};
    std::error_code ec;
    for (const auto& entry : std::filesystem::directory_iterator(std::filesystem::u8path(folder), ec)) {
        if (entry.path().extension() != ".txt") continue;
        std::string code = utf8(entry.path().stem());
        if (code == "es") continue;
        out.push_back({code, read_name(entry.path())});
    }
    return out;
}

bool load(const std::string& folder, const std::string& code) {
    g_table.clear();
    g_current = "es";
    if (code == "es" || code.empty()) return true;
    std::ifstream in(language_file(folder, code), std::ios::binary);
    if (!in) return false;
    std::string line;
    bool first = true;
    while (std::getline(in, line)) {
        if (first && line.size() >= 3 && (unsigned char)line[0] == 0xEF) line.erase(0, 3);
        first = false;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty() || line[0] == '#') continue;
        size_t tab = line.find('\t');
        if (tab == std::string::npos) continue;
        std::string translated = line.substr(tab + 1);
        if (translated.empty()) continue; // aún sin traducir
        g_table[unescape(line.substr(0, tab))] = unescape(translated);
    }
    g_current = code;
    return true;
}

const std::string& current() { return g_current; }

std::string tr(const char* spanish, const std::string& arg) {
    std::string r = tr(spanish);
    size_t p = r.find("%1");
    if (p != std::string::npos) r.replace(p, 2, arg);
    return r;
}

const char* tr(const char* spanish) {
    if (g_table.empty() || !spanish) return spanish;
    auto it = g_table.find(spanish);
    return it == g_table.end() ? spanish : it->second.c_str();
}

} // namespace I18n
