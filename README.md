<p align="center"><img src="res/MaxDs.png" width="128" alt="Logo de larpDs+"></p>

<h1 align="center">larpDs+</h1>

<p align="center">Un solo programa para jugar a <b>Nintendo DS</b> y <b>Nintendo 3DS</b> en Windows y Android.<br>
Usa <a href="https://melonds.kuribo64.net/">melonDS</a> para DS y <a href="https://azahar-emu.org/">Azahar</a> para 3DS.</p>

<p align="center"><b>Español</b> · <a href="README.en.md">English</a></p>

---

larpDs+ es una interfaz propia (Qt) que carga cada emulador como un núcleo
[libretro](https://www.libretro.com/). Abres tu biblioteca, eliges un juego y larpDs+ usa el
motor que toca.

**larpDs+ no incluye juegos, BIOS, firmware ni claves**, y no los descarga. Usa solo copias
de tus propios juegos y consolas.

## Funciones

- **Biblioteca** con portadas (se descargan solas de [GameTDB](https://www.gametdb.com/)), pestañas DS / 3DS / ★ Favoritos, búsqueda (Ctrl+F), recargar los juegos (Ctrl+R) y tiempo jugado.
- **Juegos comprimidos**: .zip, .7z y .rar (y los .zcci / .zcxi de 3DS).
- **Estados guardados** en 10 ranuras, **rebobinar** (opcional) y avance rápido con velocidad a elegir (1.5x a 6x o sin límite).
- **Mando** (XInput / SDL) con botones configurables:
  - en DS, el stick izquierdo también vale de cruceta (se puede quitar en Controles);
  - el stick derecho mueve un cursor por la pantalla táctil;
  - **modo sofá** (F10) para manejar todo con el mando.
- **Pantallas**: varias disposiciones, intercambio, ventana aparte para la pantalla inferior y filtros (LCD, TV…).
- **3DS**:
  - OpenGL o Vulkan, resolución aumentada y 3D estereoscópico (anaglifo, lado a lado…);
  - texturas HD, instalación de juegos, actualizaciones y DLC (.cia) y amiibo;
  - giroscopio: con los sensores del mando o con clic derecho y arrastrar.
  - **salas de 3DS** (Multijugador → Crear sala o Conexión directa): el inalámbrico local de los juegos con otras personas, por red local o internet (compatibles con las de Azahar), con un buscador de salas públicas (la lista la mantiene gente ajena al proyecto);
- **DS**:
  - resolución aumentada (2x a 5x) del 3D con el renderizador OpenGL de melonDS;
  - **inalámbrico local**: abre otra ventana como jugador 2 (Multijugador → Abrir otro jugador) para jugar o intercambiar entre dos partidas, o juega **con un móvil u otro PC de la misma Wi-Fi** (Multijugador → Jugar con un móvil u otro PC);
  - **internet** con servidores de fans (Multijugador → Internet de DS): intercambios, regalos y juego en línea;
  - modo DSi, ranura GBA (Pokémon, etc.) y micrófono (real, o mantener M para soplar).
- **Trucos**: Action Replay (DS) y Gateway (3DS).
- **Ajustes propios por juego** y **copias de seguridad** automáticas de las partidas.
- **Capturas** (F12) y **vídeo MP4 con sonido** (Mayús+F12).
- **Estado en Discord**: muestra a qué juegas, con la portada.
- **Idiomas**: español e inglés (Config → Idioma). Para añadir otro, mira [idiomas/](idiomas).
- **Se actualiza solo**: al abrirlo avisa si hay una versión nueva y la instala sin tocar tus partidas.

## Descargar

En [Releases](../../releases) hay un ZIP listo para usar: descomprímelo y abre `larpDs.exe`.
Es portable: las partidas y los ajustes se guardan en la misma carpeta.

Requisitos: Windows 10/11 de 64 bits y una tarjeta gráfica con OpenGL 4.3 o Vulkan.

### Android

Hay una app propia para el móvil, con los mismos motores: baja `larpDs-android-X.Y.Z.apk` de
[Releases](https://github.com/maxere86/MaxDs/releases) e instálalo. Hace falta Android 8 o posterior de 64 bits (arm64)
y, para 3DS, un móvil potente. Avisa cuando hay una versión nueva. Más detalles en [`android/`](android/README.md).

## Compilar

Necesitas:
- Visual Studio 2022 con "Desarrollo para el escritorio con C++";
- CMake 3.20 o posterior y Git;
- Qt 6 (MSVC 64 bits);
- Python 3, solo para el núcleo de 3DS.

```powershell
# Interfaz + núcleo de DS (melonDS 1.1, SDL2 y Vulkan-Headers se descargan solos)
cmake -S . -B build -DCMAKE_PREFIX_PATH=C:/Qt/6.10.3/msvc2022_64
cmake --build build --config Release --target emulador melonds_libretro --parallel

# Núcleo de 3DS (Azahar). Usa una ruta corta para -WorkDir.
.\scripts\build_azahar.ps1 -WorkDir C:\dev\azahar -OutDir .\build\bin\cores

# Copia portable lista para repartir
.\scripts\empaquetar.ps1 -Build .\build\bin -Destino C:\MaxDs -Publico

# Publicar una versión nueva (sube antes VERSION en CMakeLists.txt y haz commit)
.\scripts\publicar.ps1 -Build .\build\bin -Notas notas.md   # con -Apk larpDs-android-X.Y.Z.apk, también la app de Android
```

El programa queda en `build\bin\larpDs.exe`.

### Estructura

| Carpeta | Contenido |
|---|---|
| `app/` | El programa: carga de núcleos libretro, vídeo, audio, mando, grabación |
| `app/qt/` | La interfaz: ventana, biblioteca, configuración, modo sofá |
| `cores/melonds_libretro/` | Adaptador libretro propio para melonDS |
| `cores/azahar_extras/` | Funciones extra para Azahar (CIA, amiibo) |
| `patches/` | Parches para compilar melonDS y Azahar con Visual Studio |
| `android/` | La app para el móvil |
| `idiomas/` | Traducciones de la interfaz (`en.txt`); se ponen al día con `scripts/extraer_textos.py` |
| `scripts/` | Compilar Azahar, empaquetar, publicar y extraer los textos |

## Licencia

larpDs+ es software libre bajo la **GNU GPL versión 3** (ver [LICENSE](LICENSE)).

Incluye o usa:
- [melonDS](https://github.com/melonDS-emu/melonDS): GPLv3;
- [Azahar](https://github.com/azahar-emu/azahar), basado en Citra: GPLv3;
- [SDL2](https://www.libsdl.org/): zlib;
- [Qt 6](https://www.qt.io/): LGPLv3, enlazado de forma dinámica.

Gracias a los equipos de melonDS, Azahar y Citra: sin su trabajo este proyecto no existiría.

larpDs+ no está afiliado con Nintendo. "Nintendo DS" y "Nintendo 3DS" son marcas de Nintendo.
