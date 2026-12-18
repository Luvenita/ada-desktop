# Configures and builds Ada with the VS 2022 Build Tools (CMake + Ninja).
# Build output lives outside OneDrive to avoid sync locks on object files.
param([ValidateSet('Release','Debug','RelWithDebInfo')][string]$Config = 'Release', [switch]$Clean)
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$build = Join-Path $env:USERPROFILE "ada-build\$Config"
$vs = & "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe" -products * -latest -property installationPath
if (-not $vs) { throw "Visual Studio Build Tools not found" }
& (Join-Path $PSScriptRoot 'check-architecture.ps1')
if ($LASTEXITCODE -ne 0) { throw "architecture check failed" }
if ($Clean -and (Test-Path $build)) { Remove-Item -Recurse -Force $build }
New-Item -ItemType Directory -Force $build | Out-Null
$cmd = "call `"$vs\Common7\Tools\VsDevCmd.bat`" -arch=x64 -host_arch=x64 -no_logo && " +
       "cmake -S `"$root`" -B `"$build`" -G Ninja -DCMAKE_BUILD_TYPE=$Config && " +
       "cmake --build `"$build`""
cmd /c $cmd
if ($LASTEXITCODE -ne 0) { throw "build failed ($LASTEXITCODE)" }
"OK: $build\Ada.exe"
