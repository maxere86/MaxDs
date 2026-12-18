// Núcleos disponibles y juegos de la carpeta del usuario.
#pragma once

#include <functional>
#include <string>
#include <vector>

// Un núcleo encontrado en la carpeta cores/.
struct CoreInfo {
    std::string path;                     // ruta de la DLL
    std::string name;                     // nombre que declara (melonDS, Azahar...)
    std::string console;                  // etiqueta corta para el usuario (DS, 3DS)
    std::vector<std::string> extensions;  // en minúsculas, sin punto
};

// Abre cada DLL de `dir`, le pregunta qué juegos acepta y la vuelve a cerrar.
std::vector<CoreInfo> discover_cores(const std::string& dir);

// Índice del núcleo que acepta este archivo por su extensión, o -1.
int core_for_file(const std::vector<CoreInfo>& cores, const std::string& path);

struct GameEntry {
    std::string path;
    std::string title;
    int core = -1;   // índice en la lista de núcleos
};

// Busca juegos (hasta 3 niveles de subcarpetas) ordenados por título.
// `other` (opcional) decide el núcleo de los archivos que ninguno acepta por extensión
// (juegos comprimidos); devuelve -1 para no incluirlos.
std::vector<GameEntry> scan_games(const std::string& folder, const std::vector<CoreInfo>& cores,
                                  const std::function<int(const std::string&)>& other = {});

// "Pokemon_Edicion_Platino-.nds" -> "Pokemon Edicion Platino"
std::string title_from_path(const std::string& path);
