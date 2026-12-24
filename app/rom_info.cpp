#include "rom_info.h"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <fstream>

#include "paths.h"

namespace {

class Reader {
public:
    explicit Reader(const std::string& path) : f_(to_path(path), std::ios::binary) {
        if (f_) {
            f_.seekg(0, std::ios::end);
            size_ = static_cast<uint64_t>(f_.tellg());
        }
    }
    explicit Reader(const std::vector<uint8_t>* mem) : mem_(mem), size_(mem->size()) {}
    bool ok() const { return mem_ || bool(f_); }
    uint64_t size() const { return size_; }
    bool read(uint64_t offset, void* dst, size_t len) {
        if (mem_) {
            if (offset + len > size_) return false;
            std::memcpy(dst, mem_->data() + offset, len);
            return true;
        }
        if (!f_ || offset + len > size_) return false;
        f_.clear();
        f_.seekg(static_cast<std::streamoff>(offset));
        f_.read(static_cast<char*>(dst), static_cast<std::streamsize>(len));
        return f_.gcount() == static_cast<std::streamsize>(len);
    }
    std::vector<uint8_t> read(uint64_t offset, size_t len) {
        std::vector<uint8_t> v(len);
        if (!read(offset, v.data(), len)) v.clear();
        return v;
    }

private:
    std::ifstream f_;
    const std::vector<uint8_t>* mem_ = nullptr;
    uint64_t size_ = 0;
};

uint16_t u16(const uint8_t* p) { return uint16_t(p[0] | (p[1] << 8)); }
uint32_t u32(const uint8_t* p) { return uint32_t(p[0] | (p[1] << 8) | (p[2] << 16) | (uint32_t(p[3]) << 24)); }

// Texto UTF-16LE (terminado en 0 o al llegar a max_chars) a UTF-8.
std::string utf16_to_utf8(const uint8_t* p, size_t max_chars) {
    std::string out;
    for (size_t i = 0; i < max_chars; ++i) {
        uint32_t c = u16(p + i * 2);
        if (c == 0) break;
        if (c >= 0xD800 && c < 0xDC00 && i + 1 < max_chars) { // par sustituto
            uint32_t lo = u16(p + (i + 1) * 2);
            if (lo >= 0xDC00 && lo < 0xE000) { c = 0x10000 + ((c - 0xD800) << 10) + (lo - 0xDC00); ++i; }
        }
        if (c < 0x80) out += char(c);
        else if (c < 0x800) { out += char(0xC0 | (c >> 6)); out += char(0x80 | (c & 0x3F)); }
        else if (c < 0x10000) { out += char(0xE0 | (c >> 12)); out += char(0x80 | ((c >> 6) & 0x3F)); out += char(0x80 | (c & 0x3F)); }
        else { out += char(0xF0 | (c >> 18)); out += char(0x80 | ((c >> 12) & 0x3F)); out += char(0x80 | ((c >> 6) & 0x3F)); out += char(0x80 | (c & 0x3F)); }
    }
    return out;
}

std::vector<std::string> split_lines(const std::string& s) {
    std::vector<std::string> lines;
    size_t start = 0;
    while (start <= s.size()) {
        size_t end = s.find('\n', start);
        if (end == std::string::npos) end = s.size();
        std::string line = s.substr(start, end - start);
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
        if (!line.empty()) lines.push_back(line);
        start = end + 1;
    }
    return lines;
}

uint8_t expand5(unsigned v) { return uint8_t((v << 3) | (v >> 2)); }
uint8_t expand6(unsigned v) { return uint8_t((v << 2) | (v >> 4)); }

// ---------------------------------------------------------------- DS

bool read_nds(Reader& r, RomInfo& out) {
    uint8_t header[0x70];
    if (!r.read(0, header, sizeof(header))) return false;
    out.game_code.assign(reinterpret_cast<const char*>(header + 0x0C), 4);
    out.version = header[0x1E];
    uint32_t banner_off = u32(header + 0x68);
    if (banner_off == 0) return false;
    std::vector<uint8_t> b = r.read(banner_off, 0x840);
    if (b.empty()) return false;

    // Icono: 4x4 bloques de 8x8 píxeles, 4 bits por píxel; color 0 = transparente.
    uint32_t palette[16];
    for (int i = 0; i < 16; ++i) {
        uint16_t c = u16(&b[0x220 + i * 2]);
        palette[i] = (i == 0 ? 0u : 0xFF000000u) | (expand5(c & 0x1F) << 16) | (expand5((c >> 5) & 0x1F) << 8) |
                     expand5((c >> 10) & 0x1F);
    }
    out.icon_w = out.icon_h = 32;
    out.icon_argb.assign(32 * 32, 0);
    for (int tile = 0; tile < 16; ++tile)
        for (int y = 0; y < 8; ++y)
            for (int x = 0; x < 8; ++x) {
                uint8_t byte = b[0x20 + tile * 32 + y * 4 + x / 2];
                int index = (x & 1) ? (byte >> 4) : (byte & 0x0F);
                int px = (tile % 4) * 8 + x, py = (tile / 4) * 8 + y;
                out.icon_argb[py * 32 + px] = palette[index];
            }

    // Títulos: japonés, inglés, francés, alemán, italiano, español (0x100 bytes cada uno).
    std::string text = utf16_to_utf8(&b[0x740], 128);           // español
    if (text.empty()) text = utf16_to_utf8(&b[0x340], 128);     // inglés
    std::vector<std::string> lines = split_lines(text);
    if (!lines.empty()) {
        out.title = lines.front();
        if (lines.size() >= 3) {
            // El nombre viene partido en dos líneas ("Pokémon" / "Edición Negra"); la última es la compañía.
            out.title += " " + lines[1];
            out.publisher = lines.back();
        }
        else if (lines.size() == 2) out.publisher = lines[1];
    }
    return true;
}

// ---------------------------------------------------------------- 3DS

bool read_smdh(const std::vector<uint8_t>& s, RomInfo& out) {
    if (s.size() < 0x36C0 || std::memcmp(s.data(), "SMDH", 4) != 0) return false;
    // 16 títulos de 0x200 bytes: descripción corta (0x80), larga (0x100), editor (0x80).
    auto title = [&](int lang, int field_off, int chars) { return utf16_to_utf8(&s[0x8 + lang * 0x200 + field_off], chars); };
    int lang = title(5, 0x80, 128).empty() && title(5, 0, 64).empty() ? 1 : 5; // español o inglés
    std::string long_title = title(lang, 0x80, 128);
    std::string short_title = title(lang, 0, 64);
    std::vector<std::string> lines = split_lines(!long_title.empty() ? long_title : short_title);
    std::string joined;
    for (size_t i = 0; i < lines.size(); ++i) joined += (i ? " " : "") + lines[i];
    out.title = joined;
    out.publisher = title(lang, 0x180, 64);

    // Icono grande: 48x48 RGB565 en bloques de 8x8 con orden "Z" dentro de cada bloque.
    out.icon_w = out.icon_h = 48;
    out.icon_argb.assign(48 * 48, 0);
    const uint8_t* px = &s[0x24C0];
    int i = 0;
    for (int ty = 0; ty < 48; ty += 8)
        for (int tx = 0; tx < 48; tx += 8)
            for (int k = 0; k < 64; ++k, ++i) {
                int x = (k & 1) | ((k >> 1) & 2) | ((k >> 2) & 4);
                int y = ((k >> 1) & 1) | ((k >> 2) & 2) | ((k >> 3) & 4);
                uint16_t c = u16(px + i * 2);
                out.icon_argb[(ty + y) * 48 + tx + x] =
                    0xFF000000u | (expand5(c >> 11) << 16) | (expand6((c >> 5) & 0x3F) << 8) | expand5(c & 0x1F);
            }
    return !out.title.empty();
}

bool read_ncch(Reader& r, uint64_t base, RomInfo& out) {
    uint8_t h[0x200];
    if (!r.read(base, h, sizeof(h)) || std::memcmp(h + 0x100, "NCCH", 4) != 0) return false;
    out.title_id = uint64_t(u32(h + 0x118)) | (uint64_t(u32(h + 0x11C)) << 32); // aunque esté cifrado
    std::string product(reinterpret_cast<const char*>(h + 0x150), 16);          // "CTR-P-AJRE"
    product = product.substr(0, product.find('\0'));
    if (product.size() >= 10 && (product.compare(0, 4, "CTR-") == 0 || product.compare(0, 4, "KTR-") == 0))
        out.game_code = product.substr(6, 4);
    uint64_t unit = 0x200ull << h[0x18E];
    uint64_t exefs = base + uint64_t(u32(h + 0x1A0)) * unit;
    uint8_t ex[0x10]; // cabecera ampliada: solo se entiende sin cifrar
    if ((h[0x18F] & 4) && u32(h + 0x180) != 0 && r.read(base + 0x200, ex, sizeof(ex))) out.version_major = u16(ex + 0x0E);
    if (u32(h + 0x1A4) == 0) return false;
    // Cabecera del ExeFS: 10 archivos (nombre de 8 bytes, posición, tamaño).
    // Si el juego está cifrado aquí no aparece "icon" y se devuelve false.
    uint8_t fs[0xA0];
    if (!r.read(exefs, fs, sizeof(fs))) return false;
    for (int i = 0; i < 10; ++i) {
        const uint8_t* e = fs + i * 16;
        if (std::memcmp(e, "icon\0\0\0\0", 8) != 0) continue;
        uint32_t off = u32(e + 8), size = u32(e + 12);
        if (size < 0x36C0 || size > 0x10000) return false;
        return read_smdh(r.read(exefs + 0x200 + off, size), out);
    }
    return false;
}

bool read_ncsd(Reader& r, RomInfo& out) {
    uint8_t h[0x200];
    if (!r.read(0, h, sizeof(h)) || std::memcmp(h + 0x100, "NCSD", 4) != 0) return false;
    uint64_t unit = 0x200ull << h[0x18E];
    uint64_t first = uint64_t(u32(h + 0x120)) * unit; // partición 0: el juego
    uint8_t v[2];
    if (r.read(0x310, v, sizeof(v))) out.version = u16(v);
    return first != 0 && read_ncch(r, first, out);
}

bool read_3dsx(Reader& r, RomInfo& out) {
    uint8_t h[0x28];
    if (!r.read(0, h, sizeof(h)) || std::memcmp(h, "3DSX", 4) != 0) return false;
    if (u16(h + 4) <= 0x20) return false; // sin cabecera ampliada: no trae SMDH
    uint32_t off = u32(h + 0x20), size = u32(h + 0x24);
    if (size < 0x36C0 || size > 0x10000) return false;
    return read_smdh(r.read(off, size), out);
}

std::string lower_ext(const std::string& path) {
    size_t dot = path.find_last_of('.');
    std::string ext = dot == std::string::npos ? "" : path.substr(dot + 1);
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return ext;
}

bool read_from(Reader& r, const std::string& ext, RomInfo& out) {
    if (ext == "nds" || ext == "dsi" || ext == "srl") return read_nds(r, out);
    if (ext == "3ds" || ext == "cci") return read_ncsd(r, out);
    if (ext == "cxi" || ext == "app") return read_ncch(r, 0, out);
    if (ext == "3dsx") return read_3dsx(r, out);
    return false;
}

} // namespace

bool read_rom_info(const std::string& path_utf8, RomInfo& out) {
    out = RomInfo{};
    Reader r(path_utf8);
    if (!r.ok()) return false;
    return read_from(r, lower_ext(path_utf8), out);
}

bool read_rom_info_bytes(const std::vector<uint8_t>& head, const std::string& ext, RomInfo& out) {
    out = RomInfo{};
    Reader r(&head);
    std::string e = ext;
    std::transform(e.begin(), e.end(), e.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return read_from(r, e, out) || !out.game_code.empty();
}
