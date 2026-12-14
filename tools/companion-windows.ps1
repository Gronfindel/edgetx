param(
  [ValidateSet('Build', 'Test', 'Run')]
  [string]$Action = 'Build',
  [string]$QtRoot = 'C:\Qt\6.9.3\msvc2022_64',
  [int]$Jobs = 4
)

$ErrorActionPreference = 'Stop'
$repo = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
Set-Location $repo
$buildRoot = Join-Path $repo 'build'
$buildDir = Join-Path $buildRoot 'companion-release'
$sdlRoot = Join-Path $buildRoot 'deps\SDL2-2.32.8'
$python = Join-Path $buildRoot 'local-venv\Scripts\python.exe'
$exe = Join-Path $buildDir 'companion.exe'

if (!(Test-Path (Join-Path $QtRoot 'bin\Qt6Core.dll'))) {
  throw "Qt 6.9.3 not found in $QtRoot. Pass -QtRoot with its msvc2022_64 directory."
}
$env:PATH = "$QtRoot\bin;$sdlRoot\lib\x64;$env:PATH"
$env:QT_PLUGIN_PATH = "$QtRoot\plugins"
$env:QT_QPA_PLATFORM_PLUGIN_PATH = "$QtRoot\plugins\platforms"

if ($Action -eq 'Run') {
  if (!(Test-Path $exe)) { throw 'Companion is not built. Run this script with -Action Build first.' }
  & $exe
  exit $LASTEXITCODE
}

$submodules = & git submodule status
if ($LASTEXITCODE -ne 0) { throw 'Could not inspect Git submodules.' }
if ($submodules | Where-Object { $_ -match '^-' }) {
  Write-Host 'Initializing missing Git submodules...'
  & git submodule update --init --recursive
  if ($LASTEXITCODE -ne 0) { throw 'Git submodule initialization failed.' }
}

$vswhere = [Environment]::ExpandEnvironmentVariables('%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe')
if (!(Test-Path $vswhere)) { throw 'Visual Studio Installer not found.' }
$vs = & $vswhere -latest -version '[17.0,18.0)' -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (!$vs) { throw 'Visual Studio 2022 C++ tools not found.' }
$vcvars = Join-Path $vs 'VC\Auxiliary\Build\vcvarsall.bat'
cmd /c "`"$vcvars`" x64 >nul && set" | ForEach-Object {
  if ($_ -match '^([^=]+)=(.*)$') { [Environment]::SetEnvironmentVariable($Matches[1], $Matches[2], 'Process') }
}
if ($LASTEXITCODE -ne 0) { throw 'Could not load the MSVC and Windows SDK environment.' }
$llvm = Join-Path $vs 'VC\Tools\Llvm\x64\bin'
if (!(Test-Path "$llvm\clang.exe")) { $llvm = Join-Path $vs 'VC\Tools\Llvm\bin' }
if (!(Test-Path "$llvm\clang++.exe")) { throw 'Clang for Visual Studio not found.' }
$env:PATH = "$llvm;$QtRoot\bin;$sdlRoot\lib\x64;$env:PATH"
$env:EDGETX_VERSION_TAG = 'v2.12.4'

New-Item -ItemType Directory -Force $buildRoot, (Join-Path $buildRoot 'deps') | Out-Null
if (!(Test-Path $python)) {
  Write-Host 'Creating local Python environment...'
  & py -3 -m venv (Join-Path $buildRoot 'local-venv')
  if ($LASTEXITCODE -ne 0) { throw 'Could not create Python environment.' }
}
& $python -c "import importlib.util,sys; sys.exit(not all(importlib.util.find_spec(x) for x in ('clang','jinja2','lz4','PIL')))"
if ($LASTEXITCODE -ne 0) {
  Write-Host 'Installing build packages into build/local-venv...'
  & $python -m pip install --retries 2 --timeout 20 clang==21.1.7 jinja2==3.1.6 lz4==4.4.5 pillow==13.0.0
  if ($LASTEXITCODE -ne 0) { throw 'Python dependency installation failed; check network access.' }
}

if (!(Test-Path (Join-Path $sdlRoot 'cmake\sdl2-config.cmake'))) {
  $archive = Join-Path $buildRoot 'deps\SDL2-devel-2.32.8-VC.zip'
  $url = 'https://github.com/libsdl-org/SDL/releases/download/release-2.32.8/SDL2-devel-2.32.8-VC.zip'
  Write-Host 'Downloading SDL2 development files into build/deps...'
  & curl.exe -fL --connect-timeout 15 --max-time 180 -o $archive $url
  if ($LASTEXITCODE -ne 0) { throw 'SDL2 download failed; check access to GitHub.' }
  Expand-Archive -LiteralPath $archive -DestinationPath (Join-Path $buildRoot 'deps') -Force
  if (!(Test-Path (Join-Path $sdlRoot 'cmake\sdl2-config.cmake'))) { throw 'SDL2 archive did not contain its CMake package.' }
}

$workaround = (Resolve-Path (Join-Path $PSScriptRoot 'companion-common-autogen-workaround.cmake')).Path
Write-Host 'Configuring Companion (Release, simu)...'
& cmake --preset simu -G Ninja -B $buildDir '-DCMAKE_BUILD_TYPE=Release' '-DCMAKE_AUTOGEN_ORIGIN_DEPENDS=ON' "-DCMAKE_PROJECT_INCLUDE=$workaround" '-DPCB=X9D+' "-DCMAKE_C_COMPILER=$llvm\clang.exe" "-DCMAKE_CXX_COMPILER=$llvm\clang++.exe" "-DCMAKE_PREFIX_PATH=$QtRoot;$sdlRoot" "-DPython3_EXECUTABLE=$python" "-DQT_BIN_DIR=$QtRoot\bin" "-DQT_LIB_DIR=$QtRoot\bin" -DGVARS=YES -DHELI=YES -DLUA=YES
if ($LASTEXITCODE -ne 0) { throw 'CMake configuration failed.' }
& cmake --build $buildDir --target hardware_defs --parallel $Jobs
if ($LASTEXITCODE -ne 0) { throw 'Hardware definition generation failed.' }
$hwdefs = Join-Path $buildDir 'companion\src\hwdefs.qrc'
if (Test-Path $hwdefs) {
  & $python companion\util\generate_hwdefs_qrc.py -d "$buildDir\radio\src" -t companion\src\hwdefs.qrc.in -p HWDEF_JSON_LIST -o $hwdefs
  if ($LASTEXITCODE -ne 0) { throw 'Hardware resource generation failed.' }
}
if ($Action -eq 'Test') {
  & cmake --build $buildDir --target gtests-logviewer --parallel $Jobs
  if ($LASTEXITCODE -ne 0) { throw 'Test build failed.' }
  & "$buildDir\gtests-logviewer.exe"
  if ($LASTEXITCODE -ne 0) { throw 'Log viewer tests failed.' }
} else {
  & cmake --build $buildDir --target companion --parallel $Jobs
  if ($LASTEXITCODE -ne 0) { throw 'Companion build failed.' }
  Write-Host 'Deploying Qt and SDL runtime files next to companion.exe...'
  & "$QtRoot\bin\windeployqt.exe" --release --no-translations --no-compiler-runtime $exe
  if ($LASTEXITCODE -ne 0) { throw 'Qt runtime deployment failed.' }
  Copy-Item -LiteralPath "$sdlRoot\lib\x64\SDL2.dll" -Destination "$buildDir\SDL2.dll" -Force
  Write-Host "Companion built: $exe"
}
