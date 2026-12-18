// Rutas en UTF-8 (como las usa libretro y SDL) <-> std::filesystem::path.
// En Windows, convertir con std::string a secas usaría la página de códigos antigua y
// rompería nombres con tildes o eñes.
#pragma once

#include <filesystem>
#include <string>

inline std::filesystem::path to_path(const std::string& utf8) {
    return std::filesystem::path(std::u8string(utf8.begin(), utf8.end()));
}

inline std::string to_utf8(const std::filesystem::path& p) {
    std::u8string u = p.u8string();
    return std::string(u.begin(), u.end());
}
