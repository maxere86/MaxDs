// Datos que los propios juegos traen dentro: icono y nombre oficial.
//
// DS:  el "banner" de la cabecera: icono de 32x32 (16 colores) y el título en 6 idiomas.
// 3DS: el archivo "icon" (SMDH) del ExeFS: icono de 48x48 y títulos en 16 idiomas.
//      Solo se puede leer en juegos sin cifrar (los que Azahar abre sin claves).
// Solo se leen unos pocos KB de cada archivo.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

struct RomInfo {
    std::string title;      // en español si lo trae; si no, en inglés
    std::string subtitle;   // segunda línea del título (DS), si la hay
    std::string publisher;
    int icon_w = 0, icon_h = 0;
    std::vector<uint32_t> icon_argb; // fila a fila, 0xAARRGGBB
    uint64_t title_id = 0;  // 3DS: identificador del juego (0 si no se sabe)
    std::string game_code;  // código de 4 letras (DS: "CPUS", 3DS: "AJRE"); sirve para buscar la portada
};

// Devuelve false si el formato no se reconoce o no tiene datos legibles.
bool read_rom_info(const std::string& path_utf8, RomInfo& out);
// Lo mismo con el principio del archivo ya en memoria (juegos comprimidos). `ext` sin punto.
// Si el icono queda fuera de esos bytes, se devuelve al menos el código del juego.
bool read_rom_info_bytes(const std::vector<uint8_t>& head, const std::string& ext, RomInfo& out);
