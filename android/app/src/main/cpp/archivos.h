#pragma once
#include "libretro.h"

// El acceso a archivos del núcleo de 3DS. Android no da la ruta del juego, solo un descriptor ya abierto:
// el núcleo pide `game_path` y aquí se lee de `fd`. Todo lo demás son archivos normales.
retro_vfs_interface* files_interface();
// Instalar un .cia: cuánto se ha leído (0 a 1). Si deja de poder leerse, el núcleo se quedaría esperando para siempre:
// se le dan ceros hasta el final y files_failed() lo dice.
void files_set_strict(bool on);
float files_progress();
bool files_failed();
void files_set_game(const char* game_path, int fd); // fd = -1: ninguno. No se queda con el descriptor.
