# Publica una versión nueva de larpDs+ en GitHub (Releases). Los que tengan larpDs+ la verán al abrirlo.
#
#   .\scripts\publicar.ps1 -Build .\build\bin -Notas notas.md
#
# Antes:
#   1. Sube la versión en CMakeLists.txt: project(... VERSION x.y.z) y compila (larpDs.exe y los núcleos).
#   2. Haz commit de los cambios.
#   3. Inicia sesión una vez con: gh auth login
#
# El script comprueba que todo cuadra, crea la etiqueta vX.Y.Z, sube el código y publica el ZIP.
param(
    [Parameter(Mandatory)] [string] $Build,
    [Parameter(Mandatory)] [string] $Notas,      # archivo .md con la lista de cambios
    [string] $Apk = "",                          # app de Android, si también hay versión nueva: larpDs-android-X.Y.Z.apk
    [string] $FuentesMelonDS = ""                # para copiar el texto de la licencia GPLv3
)
$ErrorActionPreference = 'Stop'
$raiz = Split-Path $PSScriptRoot -Parent
$gh = (Get-Command gh -ErrorAction SilentlyContinue).Source
if (-not $gh) { $gh = 'C:\Program Files\GitHub CLI\gh.exe' }
if (-not (Test-Path $gh)) { throw 'Falta GitHub CLI: winget install GitHub.cli' }

# ---- Comprobaciones
$cmake = Get-Content (Join-Path $raiz 'CMakeLists.txt') -Raw
if ($cmake -notmatch 'project\(\w+ VERSION (\d+\.\d+\.\d+)') { throw 'No encuentro la versión en CMakeLists.txt' }
$version = $Matches[1]
$tag = "v$version"
$exe = (Get-Item (Join-Path $Build 'larpDs.exe')).VersionInfo.ProductVersion
if ($exe -ne $version) { throw "larpDs.exe es la versión $exe pero CMakeLists.txt dice ${version}: vuelve a compilar." }
foreach ($core in 'melonds_libretro.dll', 'azahar_libretro.dll') {
    if (-not (Test-Path (Join-Path $Build "cores\$core"))) { throw "Falta cores\$core en $Build" }
}
if (-not (Test-Path $Notas)) { throw "No existe el archivo de notas $Notas" }
# La app busca las versiones nuevas por el nombre del archivo.
if ($Apk -and -not ((Test-Path $Apk) -and (Split-Path $Apk -Leaf) -match '^larpDs-android-\d+\.\d+\.\d+\.apk$')) { throw "El APK no existe o no se llama larpDs-android-X.Y.Z.apk: $Apk" }
if (git -C $raiz status --porcelain) { throw 'Hay cambios sin commit: haz commit antes de publicar.' }
if (git -C $raiz tag --list $tag) { throw "La etiqueta $tag ya existe: sube la versión en CMakeLists.txt." }
& $gh auth status *> $null
if ($LASTEXITCODE) { throw 'GitHub CLI no tiene la sesión iniciada: gh auth login' }

# ---- Empaquetar
$tmp = Join-Path ([IO.Path]::GetTempPath()) "maxds-publicar-$version"
if (Test-Path $tmp) { Remove-Item $tmp -Recurse -Force }
$carpeta = Join-Path $tmp 'larpDs+'
& (Join-Path $PSScriptRoot 'empaquetar.ps1') -Build $Build -Destino $carpeta -FuentesMelonDS $FuentesMelonDS -Publico
$zip = Join-Path $tmp "MaxDs-$version-windows-x64.zip"
Compress-Archive -Path $carpeta -DestinationPath $zip -CompressionLevel Optimal
Write-Host ("ZIP: {0:N1} MB" -f ((Get-Item $zip).Length / 1MB))

# ---- Subir el código y la etiqueta, y publicar
# git y gh escriben su progreso en stderr: no es un error (se mira $LASTEXITCODE).
$ErrorActionPreference = 'Continue'
git -C $raiz push origin HEAD
if ($LASTEXITCODE) { throw 'git push falló' }
git -C $raiz tag -a $tag -m "larpDs+ $version"
git -C $raiz push origin $tag
if ($LASTEXITCODE) { throw 'no se pudo subir la etiqueta' }
$archivos = @($zip) + @($Apk | Where-Object { $_ })
& $gh release create $tag $archivos --repo maxere86/MaxDs --title "larpDs+ $version" --notes-file $Notas --latest
if ($LASTEXITCODE) { throw 'gh release create falló' }
Remove-Item $tmp -Recurse -Force
Write-Host "Publicada larpDs+ $version : https://github.com/maxere86/MaxDs/releases/tag/$tag"
