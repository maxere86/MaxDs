// melonDS incluye <dirent.h> en FATStorage.cpp pero no lo usa (usa std::filesystem).
// Visual Studio no trae ese archivo, así que basta con uno vacío.
#pragma once
