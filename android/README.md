# larpDs+ para Android

App propia para el móvil (Kotlin y Jetpack Compose) con los mismos núcleos que la versión de Windows: DS
(`cores/melonds_libretro`, melonDS 1.1) y 3DS (Azahar). Android 8 o posterior, arm64; para 3DS, OpenGL ES 3.2.
Los juegos de 3DS tienen que estar descifrados (`.3ds`, `.cci`, `.cxi`, `.3dsx`).
Los `.cia` descifrados (juegos, actualizaciones y DLC) se instalan desde Ajustes → «Instalar .cia».

Al abrirse busca en las publicaciones de GitHub un archivo `larpDs-android-X.Y.Z.apk` más nuevo y pregunta si actualizar.

- `app/src/main/cpp`: ejecuta el núcleo; imagen y filtros (OpenGL ES), sonido y micrófono (AAudio), botones,
  rebobinar y logros.
- `app/src/main/cpp/cerca.cpp`: juego inalámbrico entre móviles de la misma red Wi-Fi (UDP, puerto 7073, hasta 4).
- `app/src/main/cpp/archivos.cpp`: deja al núcleo de 3DS leer el juego por trozos desde el permiso que da Android.
- `app/src/main/java`: biblioteca, ajustes, pantalla de juego y botones táctiles.
- `app/src/main/res/values*`: textos en español e inglés.

## Compilar

Hace falta JDK 21, Gradle 9.9 y el SDK de Android (plataforma 37.1, NDK 28.2.13676358, CMake 3.31.6), con su carpeta
en `android/local.properties` (`sdk.dir=...`). El código de melonDS y de rcheevos se descarga solo la primera vez;
a melonDS se le aplica `melonds-gles.patch` para que su renderizador OpenGL funcione en móviles.

El motor de 3DS se compila aparte, una vez, desde la carpeta del proyecto (sin él, la app abre solo juegos de DS):

    .\scripts\build_azahar.ps1 -WorkDir C:\dev\azahar -OutDir .\build\android\azahar -Android arm64-v8a

Y la app:

    cd android
    gradle assembleRelease             # móviles (arm64)
    gradle assembleRelease -Ppruebas   # Android simulado en el PC (x86_64)

El APK queda en `build/android/gradle/app/outputs/apk/release`. Se firma con la firma de pruebas del PC que lo compila.

## Créditos

- [melonDS](https://github.com/melonDS-emu/melonDS) (GPLv3): el emulador de DS.
- [Azahar](https://github.com/azahar-emu/azahar) (GPLv3): el emulador de 3DS.
- [melonDS Android](https://github.com/rafaelvcaetano/melonDS-android) (GPLv3), de Rafael Caetano: los cambios de
  `melonds-gles.patch`, el formato de las listas de trucos y varios filtros. No es código suyo el resto de la app.
- Filtros: xBR, de Hyllian; HQ4x, de guest(r); interpolación de Iñigo Quílez; LCD, de Gigaherz; líneas, de Themaister.
- [rcheevos](https://github.com/RetroAchievements/rcheevos) (MIT): logros de RetroAchievements.
