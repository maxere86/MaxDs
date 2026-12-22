// Idiomas de larpDs+. El texto del código está en español; cada idioma es un archivo
// idiomas/<código>.txt junto a larpDs.exe, con una línea por texto:
//     texto en español<TAB>traducción
// (\n, \t y \\ escritos así). Lo que no está traducido se queda en español.
// scripts/extraer_textos.py busca los textos marcados y pone al día los archivos.
#pragma once

#include <string>
#include <vector>

namespace I18n {

struct Language {
    std::string code;   // "es", "en"...
    std::string name;   // "Español", "English"...
};

// Idiomas disponibles: español (el del código) y cada idiomas/*.txt de la carpeta.
std::vector<Language> available(const std::string& folder_utf8);
// Carga un idioma ("es" = sin traducir). Devuelve false si no se encontró su archivo.
bool load(const std::string& folder_utf8, const std::string& code);
const std::string& current();

// Traducción del texto en español (el mismo puntero si no hay traducción).
const char* tr(const char* spanish);
// Igual, cambiando %1 por arg (para el código sin Qt).
std::string tr(const char* spanish, const std::string& arg);

} // namespace I18n

// Marca un texto para traducir sin traducirlo aún (listas estáticas): se traduce al usarlo con T.
#define N(text) text
