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

// Juegos de 3DS instalados desde un .cia: su programa principal, dentro de la SD emulada (`save_dir`/Azahar/sdmc).
std::vector<GameEntry> scan_installed(const std::string& save_dir, const std::vector<CoreInfo>& cores);
// Lo que hay instalado de un juego de 3DS en la SD emulada: el propio juego, su actualización y sus DLC.
struct InstalledTitle {
    int version = -1;            // número interno (el del .tmd); -1 = no está instalado
    int contents = 0, total = 0; // DLC: paquetes instalados y los que existen (sin contar el índice)
};
enum class TitleKind : unsigned { Game = 0x00040000, Update = 0x0004000E, Dlc = 0x0004008C };
InstalledTitle installed_title(const std::string& save_dir, unsigned long long title_id, TitleKind kind);
// 7168 -> "7.0.0 (v7168)"
std::string version_text_3ds(int version);
// Número de 16 cifras de un juego instalado ("0004000000030800"), o "" si la ruta no es de uno instalado.
std::string installed_id(const std::string& path);
// Nombre para los archivos de un juego (portada, trucos, estados…). El del archivo, salvo en los instalados:
// todos se llaman "00000000.app", así que se usa su número.
std::string game_stem(const std::string& path);

// "Pokemon_Edicion_Platino-.nds" -> "Pokemon Edicion Platino"
std::string title_from_path(const std::string& path);
