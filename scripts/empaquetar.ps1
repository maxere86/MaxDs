# Crea o actualiza una copia portátil del emulador, lista para usar con doble clic.
#
#   .\empaquetar.ps1 -Build <carpeta build\bin> -Destino <carpeta> [-Publico]
#
# -Publico: versión para repartir (GitHub): sin ajustes, partidas ni archivos de depuración.
#
# - Los archivos del programa (exe, Qt, núcleos, runtime de Visual C++) se copian siempre.
# - Los datos del usuario (MaxDs.ini, saves, system) solo se copian si en el destino
#   todavía no existen: al actualizar NUNCA se sobrescriben partidas ni ajustes.
# - Los estados guardados (states) no se copian; la carpeta se crea vacía.
param(
    [Parameter(Mandatory)] [string] $Build,
    [Parameter(Mandatory)] [string] $Destino,
    [string] $FuentesMelonDS = "",   # para copiar el texto de la licencia GPLv3
    [string] $Redist = "",           # carpeta Microsoft.VC143.CRT (se busca sola si está vacía)
    [switch] $Publico
)
$ErrorActionPreference = 'Stop'

$Build = (Resolve-Path $Build).Path
if (-not (Test-Path "$Build\larpDs.exe")) { throw "No está larpDs.exe en $Build" }

# No se puede actualizar mientras el emulador de destino está abierto.
$exes = 'larpDs.exe', 'MaxDs.exe', 'emulador.exe' | ForEach-Object { Join-Path $Destino $_ }   # los dos últimos: nombres antiguos
$abierto = Get-Process larpDs, MaxDs, emulador -ErrorAction SilentlyContinue | Where-Object { $exes -contains $_.Path }
if ($abierto) { throw "Cierra el emulador de $Destino antes de actualizarlo." }

New-Item -ItemType Directory -Force $Destino | Out-Null
$nuevo = -not ((Test-Path (Join-Path $Destino 'MaxDs.ini')) -or (Test-Path (Join-Path $Destino 'emulador.ini')))
# El programa antes se llamaba emulador.exe y luego MaxDs.exe: se quitan (los ajustes siguen en MaxDs.ini).
foreach ($viejo in 'emulador.exe', 'emulador.pdb', 'MaxDs.exe', 'MaxDs.pdb') {
    $p = Join-Path $Destino $viejo
    if (Test-Path $p) { Remove-Item $p -Force }
}

# ---- Programa
$programa = @(
    'larpDs.exe', 'larpDs.pdb', 'Qt6Core.dll', 'Qt6Gui.dll', 'Qt6Widgets.dll', 'Qt6Network.dll', 'icuuc.dll',
    'platforms', 'styles', 'imageformats', 'translations', 'tls', 'idiomas'
)
if ($Publico) { $programa = $programa | Where-Object { $_ -notlike '*.pdb' } }
foreach ($p in $programa) {
    $src = Join-Path $Build $p
    if (-not (Test-Path $src)) { Write-Warning "Falta $p"; continue }
    Copy-Item $src -Destination $Destino -Recurse -Force
}
# El actualizador de las versiones 1.x busca y abre MaxDs.exe: sin esta copia no podrían actualizarse.
# Si está larpDs.exe al lado, MaxDs.exe solo lo abre.
if ($Publico) { Copy-Item "$Build\larpDs.exe" (Join-Path $Destino 'MaxDs.exe') -Force }
$cores = Join-Path $Destino 'cores'
New-Item -ItemType Directory -Force $cores | Out-Null
foreach ($c in 'azahar_libretro.dll', 'melonds_libretro.dll', 'melonds_libretro.pdb') {
    if ($Publico -and $c -like '*.pdb') { continue }
    $src = Join-Path "$Build\cores" $c
    if (Test-Path $src) { Copy-Item $src -Destination $cores -Force }
}

# ---- Runtime de Visual C++ (para que funcione en equipos sin Visual Studio)
if (-not $Redist) {
    $vs = Get-ChildItem 'C:\Program Files\Microsoft Visual Studio\2022\*\VC\Redist\MSVC\*\x64\Microsoft.VC143.CRT' -Directory -ErrorAction SilentlyContinue |
          Sort-Object FullName -Descending | Select-Object -First 1
    if ($vs) { $Redist = $vs.FullName }
}
if ($Redist) {
    foreach ($d in 'msvcp140.dll', 'msvcp140_1.dll', 'msvcp140_2.dll', 'msvcp140_atomic_wait.dll',
                   'vcruntime140.dll', 'vcruntime140_1.dll', 'concrt140.dll') {
        Copy-Item (Join-Path $Redist $d) -Destination $Destino -Force
    }
} else {
    Write-Warning 'No se encontró el runtime de Visual C++: el programa necesitará tenerlo instalado.'
}

# ---- Licencias y léeme
if ($FuentesMelonDS -and (Test-Path "$FuentesMelonDS\LICENSE")) {
    Copy-Item "$FuentesMelonDS\LICENSE" (Join-Path $Destino 'LICENCIA-GPLv3.txt') -Force
}
$fecha = Get-Date -Format 'yyyy-MM-dd HH:mm'
$version = (Get-Item "$Build\larpDs.exe").VersionInfo.ProductVersion
@"
larpDs+ $version  -  emulador de DS y 3DS  (compilado el $fecha)
======

Abrir: doble clic en larpDs.exe (MaxDs.exe, si está, es el nombre antiguo y abre lo mismo).
La carpeta es portátil: puedes moverla a donde quieras.

Carpetas
  saves\           partidas de los juegos (.sav de DS; las de 3DS en saves\Azahar)
  states\          estados guardados (F5 / F9)
  portadas\        portadas que eliges (clic derecho en un juego -> Elegir portada)
  trucos\          trucos de cada juego (Sistema -> Trucos, Ctrl+T)
  respaldos\       copias de seguridad de tus partidas (Archivo -> Partida guardada)
  capturas\        capturas de pantalla (F12) y vídeos (Mayús+F12)
  version_anterior\ la versión de antes de la última actualización (se puede borrar)
  idiomas\          traducciones de la interfaz (Config -> Idioma / Language)
  cache\            juegos comprimidos ya descomprimidos (se puede borrar)
  saves\GBA\       partidas de los juegos de GBA puestos en la ranura GBA
  system\melonDS\  opcional: tus BIOS de DS (bios9.bin, bios7.bin, firmware.bin)
                   y, para el modo DSi, bios9i.bin, bios7i.bin, dsi_firmware.bin, dsi_nand.bin
  MaxDs.ini        tus ajustes (controles, carpetas, volumen...)
  Estas carpetas se pueden cambiar en Config -> Carpetas.

Motor gráfico de 3DS: Ver -> Motor gráfico (OpenGL o Vulkan). Se aplica al volver a abrir el juego.
Micrófono: Sistema -> Micrófono. Mantén M para soplar.
Modo sofá (F10): pantalla completa y todo con el mando. El botón Xbox abre el menú del juego.
Mando: stick derecho = cursor de la pantalla táctil, pulsarlo (R3) = tocar. Avance rápido: View + RT.
Giroscopio (3DS): los sensores del mando (DualShock 4, DualSense, Switch Pro) o clic derecho y arrastrar.
Favoritos: clic derecho en un juego (o Y con el mando) y pestaña "Favoritos".
F12: captura de pantalla. Mayús+F12: empezar o parar un vídeo MP4 con sonido. Se guardan en la carpeta capturas.
Ranura GBA (DS), actualizaciones y DLC .cia (3DS), amiibo (3DS): en el menú Sistema.
Idioma: Config -> Idioma / Language (español o inglés).
Juegos comprimidos (.zip, .7z, .rar): se descomprimen solos en la carpeta cache al abrirlos.
Resolución aumentada en DS: Ver -> Resolución interna (se aplica al volver a abrir el juego).
Inalámbrico local de DS: Multijugador -> Abrir otro jugador. Cada jugador tiene su partida "(jugador N).sav".
Internet de DS: Multijugador -> Internet de DS (servidores de fans, ajenos a larpDs+). Apagado de fábrica.
Salas de 3DS: con el juego abierto, Multijugador -> Crear sala o Conexión directa. Para jugar por internet, quien
crea la sala abre el puerto UDP 24872 en su router, o todos usan una VPN como Tailscale o ZeroTier.
Portadas: se descargan solas de GameTDB (se puede desactivar en Config).
3D estereoscópico y texturas HD (3DS): en el menú Ver.
Ajustes propios de un juego: Sistema -> Ajustes propios para este juego.
Cada partida se copia sola en respaldos\ una vez al día, al abrir el juego (se guardan las 10 últimas).

Actualizaciones: al abrirse, larpDs+ avisa si hay una versión nueva en GitHub y la instala sin tocar
tus partidas ni ajustes. Se puede desactivar en Ayuda -> Buscar actualizaciones al abrir.

Este programa no incluye juegos, BIOS ni claves: usa copias de tus propios juegos y consolas.

Licencias
  larpDs+ ................... GPLv3 (ver LICENCIA-GPLv3.txt)
  melonDS (núcleo de DS) ... GPLv3  - https://melonds.kuribo64.net
  Azahar (núcleo de 3DS) ... GPLv3  - https://azahar-emu.org
  Qt 6 ..................... LGPLv3 - https://www.qt.io  (texto: https://www.gnu.org/licenses/lgpl-3.0.txt)
  SDL2 ..................... zlib   - https://libsdl.org
  Runtime de Visual C++ .... redistribuible de Microsoft
"@ | Set-Content -Path (Join-Path $Destino 'LEEME.txt') -Encoding utf8

# ---- Datos del usuario: solo la primera vez
foreach ($d in 'saves', 'states', 'portadas', 'trucos', 'system\melonDS') { New-Item -ItemType Directory -Force (Join-Path $Destino $d) | Out-Null }
if ($Publico) {
    Write-Host "Versión pública creada en $Destino (sin ajustes ni partidas)."
} elseif ($nuevo) {
    if (Test-Path "$Build\MaxDs.ini") { Copy-Item "$Build\MaxDs.ini" -Destination $Destino }
    foreach ($d in 'saves', 'system') {
        $src = Join-Path $Build $d
        if (-not (Test-Path $src)) { continue }
        # robocopy /XC /XN /XO: solo archivos que no existen en el destino; nunca sobrescribe.
        robocopy $src (Join-Path $Destino $d) /E /XC /XN /XO /NJH /NJS /NFL /NDL /NP | Out-Null
        if ($LASTEXITCODE -ge 8) { throw "Error copiando $d (robocopy $LASTEXITCODE)" }
        $global:LASTEXITCODE = 0
    }
    Write-Host "Copia nueva creada en $Destino (con tus ajustes y partidas actuales)."
} else {
    Write-Host "Programa actualizado en $Destino (partidas y ajustes sin tocar)."
}
