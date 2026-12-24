# Compila el núcleo libretro de Azahar (3DS) con Visual Studio 2022 y lo copia a cores/.
#
# Uso:
#   .\scripts\build_azahar.ps1 -WorkDir C:\dev\azahar -OutDir .\build\bin\cores
# Para la app de Android (con el NDK, sin Visual Studio): arm64-v8a los móviles, x86_64 el simulado
#   .\scripts\build_azahar.ps1 -WorkDir C:\dev\azahar -OutDir .\build\android\azahar -Android arm64-v8a
#
# WorkDir debe ser una ruta CORTA (git falla con rutas muy largas).
# Requisitos: Git, CMake, Python 3 (para los shaders de Vulkan), Visual Studio 2022 con
# "Desarrollo para el escritorio con C++".

param(
    [Parameter(Mandatory)] [string] $WorkDir,
    [Parameter(Mandatory)] [string] $OutDir,
    # Versión de Azahar probada con larpDs+ (commit del 17/12/2026). Admite también una rama o etiqueta.
    [string] $Ref = "9103e90217ea1ca7252dd03e2cc73d366fe0c91f",
    [ValidateSet("", "arm64-v8a", "x86_64")] [string] $Android = "",
    [string] $Sdk = $(if ($env:ANDROID_HOME) { $env:ANDROID_HOME } else { "$HOME\Android\sdk" })
)
$ErrorActionPreference = "Stop"
$src   = Join-Path $WorkDir "src"
$build = Join-Path $WorkDir "build"
$patch = Join-Path $PSScriptRoot "..\patches\azahar-msvc-libretro.patch"

# 1. Descargar Azahar con sus submódulos
if (-not (Test-Path $src)) {
    if ($Ref -match '^[0-9a-f]{40}$') {
        # Un commit concreto: se descarga solo ese
        git -c core.longpaths=true init -q $src
        git -C $src remote add origin https://github.com/azahar-emu/azahar.git
        git -C $src -c core.longpaths=true fetch --depth 1 origin $Ref
        if ($LASTEXITCODE) { throw "no se pudo descargar Azahar $Ref" }
        git -C $src -c advice.detachedHead=false checkout -q FETCH_HEAD
        git -C $src -c core.longpaths=true submodule update --init --recursive --depth 1 -j 8
        if ($LASTEXITCODE) { throw "no se pudieron descargar los submódulos" }
    } else {
        git -c core.longpaths=true clone --depth 1 --branch $Ref --recurse-submodules --shallow-submodules -j 8 `
            https://github.com/azahar-emu/azahar.git $src
        if ($LASTEXITCODE) { throw "git clone falló" }
    }
    # Arreglo: avisos de variables sin usar que Visual Studio trata como errores
    git -C $src apply (Resolve-Path $patch)
    if ($LASTEXITCODE) { throw "no se pudo aplicar el parche" }
}

# 1b. Trucos: el núcleo libretro de Azahar trae retro_cheat_set vacío; aquí se conecta al motor
#     de trucos Gateway de Azahar. Se aplica solo una vez.
$lr = Join-Path $src "src\citra_libretro\citra_libretro.cpp"
$code = [IO.File]::ReadAllText($lr)
if (-not $code.Contains("Cheats::GatewayCheat")) {
    $code = [regex]::Replace($code, '#include "core/core.h"', "#include `"core/cheats/cheats.h`"`n#include `"core/cheats/gateway_cheat.h`"`n#include `"core/core.h`"", 1)
    $code = [regex]::Replace($code, 'void retro_cheat_reset\(\)\s*\{\}', @"
void retro_cheat_reset() {
    auto& engine = Core::System::GetInstance().CheatEngine();
    while (!engine.GetCheats().empty())
        engine.RemoveCheat(0);
}
"@)
    $code = [regex]::Replace($code, 'void retro_cheat_set\(unsigned index, bool enabled, const char\* code\)\s*\{\}', @"
// Códigos Gateway: pares "XXXXXXXX YYYYYYYY" separados por '+' o saltos de línea.
void retro_cheat_set(unsigned index, bool enabled, const char* code) {
    if (!code)
        return;
    std::string text(code);
    std::replace(text.begin(), text.end(), '+', '\n');
    auto cheat = std::make_shared<Cheats::GatewayCheat>("Truco " + std::to_string(index), text, "");
    cheat->SetEnabled(enabled);
    Core::System::GetInstance().CheatEngine().AddCheat(std::move(cheat));
}
"@)
    if (-not $code.Contains("Cheats::GatewayCheat")) { throw "no se pudieron añadir los trucos a Azahar" }
    [IO.File]::WriteAllText($lr, $code, (New-Object Text.UTF8Encoding $false))
}

# 1c. Funciones extra de larpDs+ (instalar .cia, amiibo): se añaden al final del núcleo libretro.
$code = [IO.File]::ReadAllText($lr)
if (-not $code.Contains("==== larpDs+: funciones extra de Azahar ====")) {
    $extras = [IO.File]::ReadAllText((Join-Path $PSScriptRoot "..\cores\azahar_extras\maxds_extras.cpp"))
    # Las salas necesitan la red encendida mientras el núcleo está abierto.
    $code = $code.Replace("`r`n", "`n")
    $code = $code.Replace("void retro_init() {", "static void maxds_network_init();`nstatic void maxds_network_shutdown();`n`nvoid retro_init() {")
    $code = $code.Replace("    LibRetro::Input::Init();`n}", "    LibRetro::Input::Init();`n    maxds_network_init();`n}")
    $code = $code.Replace("    delete emu_instance;`n", "    maxds_network_shutdown();`n    delete emu_instance;`n")
    if ([regex]::Matches($code, "maxds_network_(init|shutdown)\(\);").Count -ne 4) { throw "no se pudieron añadir las salas a Azahar" }
    [IO.File]::WriteAllText($lr, $code.TrimEnd() + "`n`n" + $extras, (New-Object Text.UTF8Encoding $false))
}

if ($Android) {
    # Arreglos solo para Android: compilar con versiones nuevas y no ir a 1 imagen por segundo con ANGLE.
    $err = [IO.File]::ReadAllText((Join-Path $src "src\common\error.cpp"))
    if (-not $err.Contains("__ANDROID_API__ >= 23")) {
        git -C $src apply --ignore-whitespace (Resolve-Path (Join-Path $PSScriptRoot "..\cores\azahar_extras\android.patch"))
        if ($LASTEXITCODE) { throw "no se pudo aplicar android.patch" }
    }
    $build = Join-Path $WorkDir $(if ($Android -eq "x86_64") { "x64" } else { "a64" })
    $sdkPath = $Sdk.Replace("\", "/")
    $bin = "$sdkPath/cmake/3.31.6/bin"
    & "$bin/cmake.exe" -G Ninja "-DCMAKE_MAKE_PROGRAM=$bin/ninja.exe" -S $src -B $build `
        "-DCMAKE_TOOLCHAIN_FILE=$sdkPath/ndk/28.2.13676358/build/cmake/android.toolchain.cmake" "-DANDROID_ABI=$Android" `
        -DANDROID_PLATFORM=android-26 "-DANDROID_STL=c++_static" -DCMAKE_BUILD_TYPE=Release `
        -DENABLE_LIBRETRO=ON -DENABLE_OPENGL=ON -DENABLE_VULKAN=ON -DENABLE_LTO=OFF -DENABLE_TESTS=OFF
    if ($LASTEXITCODE) { throw "la configuración de CMake falló" }
    & "$bin/cmake.exe" --build $build --target citra_libretro
    if ($LASTEXITCODE) { throw "la compilación falló" }
    New-Item -ItemType Directory -Force (Join-Path $OutDir $Android) | Out-Null
    # Gradle quita los símbolos al hacer el APK y busca las bibliotecas por "lib*.so".
    Copy-Item (Join-Path $build "bin\Release\azahar_libretro.so") (Join-Path $OutDir "$Android\libazahar_libretro.so") -Force
    Write-Host "Listo: $(Join-Path $OutDir "$Android\libazahar_libretro.so")"
    exit 0
}

# 2. Configurar: versión libretro con OpenGL y Vulkan, sin LTO ni tests
cmake -S $src -B $build -G "Visual Studio 17 2022" -A x64 `
    -DENABLE_LIBRETRO=ON -DENABLE_VULKAN=ON -DENABLE_LTO=OFF -DENABLE_TESTS=OFF
if ($LASTEXITCODE) { throw "la configuración de CMake falló" }

# 3. Arreglo: el ensamblador de Visual Studio no crea las subcarpetas de los .asm de cryptopp
Get-ChildItem (Join-Path $src "externals\cryptopp\src") -Recurse -Filter *.asm | ForEach-Object {
    $rel = $_.DirectoryName.Substring((Join-Path $src "externals\cryptopp").Length + 1)
    New-Item -ItemType Directory -Force (Join-Path $build "externals\cryptopp\cryptopp.dir\Release\$rel") | Out-Null
}

# 4. Compilar (la primera vez tarda bastante)
cmake --build $build --target citra_libretro --config Release --parallel
if ($LASTEXITCODE) { throw "la compilación falló" }

# 5. Copiar el núcleo
New-Item -ItemType Directory -Force $OutDir | Out-Null
Copy-Item (Join-Path $build "bin\Release\azahar_libretro.dll") $OutDir -Force
Write-Host "Listo: $(Join-Path $OutDir 'azahar_libretro.dll')"
