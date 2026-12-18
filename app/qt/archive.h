// Juegos dentro de archivos comprimidos (.zip, .7z, .rar).
//
// Se usa el tar.exe que trae Windows 10/11 (libarchive), que lee los tres formatos.
// Para jugar, el juego se descomprime una vez en la carpeta "cache" con el nombre del archivo
// comprimido ("Pokemon.zip" -> "cache\Pokemon.nds"), así las partidas, los trucos y las portadas
// se llaman igual que si el juego no estuviera comprimido.
#pragma once

#include <QByteArray>
#include <QString>
#include <functional>

namespace Archive {

bool is_archive(const QString& path);           // por la extensión
QStringList patterns();                          // "*.zip", "*.7z", "*.rar"

// El primer archivo de dentro que `accepts` acepta (por su nombre). Se recuerda mientras el
// comprimido no cambie. Devuelve false si no hay ninguno o no se puede leer.
struct Entry { QString name; qint64 size = 0; };
bool find_game(const QString& archive, const std::function<bool(const QString&)>& accepts, Entry& out);

// Los primeros `max` bytes del archivo de dentro (para leer el nombre y el icono del juego).
QByteArray read_head(const QString& archive, const QString& inner, qint64 max);

// Descomprime `inner` en `dest`. `progress(hecho, total)` se llama de vez en cuando y puede devolver
// false para cancelar. Si algo falla, `dest` no queda a medias.
bool extract(const QString& archive, const Entry& inner, const QString& dest,
             const std::function<bool(qint64, qint64)>& progress, QString& error);

} // namespace Archive
