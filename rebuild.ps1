# rebuild.ps1 -- MEZ68008 firmware: build in one command.
#
# Place this file in the repo root (next to CMakeLists.txt) and run:
#   .\rebuild.ps1           incremental configure + build
#   .\rebuild.ps1 -Clean    delete build\ first, then configure + build
#
# Why this exists (2026-12-19, fresh clone on Windows 11):
# the repo has no .vscode folder, so the Pico extension does not inject
# its environment into a plain PowerShell terminal, and ninja.exe under
# ~\.pico-sdk is not on PATH -- cmake stops with
# "CMAKE_MAKE_PROGRAM is not set". SDK / toolchain / picotool are found
# by CMakeLists.txt itself via ~\.pico-sdk\cmake\pico-vscode.cmake,
# so only the ninja PATH needs fixing here.
# Build type is pinned to Release: VS Code's CMake extension may
# reconfigure build\ as Debug (seen on EMUC68000-PGA2350B,
# 2026-12-19, where the Debug build failed in the assembler).
# Firmware timing also assumes Release.
# Note: this repo pins SDK 2.2.0 / toolchain 14_2_Rel1 in
# CMakeLists.txt, older than EMUC's 2.3.1 / 15_2_Rel1, so a fresh
# PC may need those components installed by the Pico extension.
param([switch]$Clean)

$ErrorActionPreference = "Stop"
Set-Location $PSScriptRoot

if (-not (Test-Path "CMakeLists.txt")) {
    throw "CMakeLists.txt not found. Put rebuild.ps1 in the repo root, next to CMakeLists.txt."
}

$ninja = Get-ChildItem "$env:USERPROFILE\.pico-sdk" -Recurse -Filter ninja.exe -ErrorAction SilentlyContinue |
    Sort-Object FullName -Descending | Select-Object -First 1
if (-not $ninja) {
    throw "ninja.exe not found under $env:USERPROFILE\.pico-sdk. Install the Pico components first (Pico extension: Import Project / Manage Components)."
}
if ($env:Path -notlike "*$($ninja.DirectoryName)*") {
    $env:Path = "$($ninja.DirectoryName);$env:Path"
}
Write-Host "ninja: $($ninja.FullName)"

if ($Clean -and (Test-Path "build")) {
    Remove-Item -Recurse -Force "build"
}

cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
if ($LASTEXITCODE -ne 0) {
    throw "cmake configure failed (exit $LASTEXITCODE). Try: .\rebuild.ps1 -Clean"
}

cmake --build build
if ($LASTEXITCODE -ne 0) {
    throw "build failed (exit $LASTEXITCODE)."
}

$uf2 = Get-Item "build\EMUZ80_RP2040_PCB_MEZ68008_Firmware.uf2"
Write-Host ""
Write-Host ("UF2:   {0}" -f $uf2.FullName)
Write-Host ("Built: {0}  Size: {1} bytes" -f $uf2.LastWriteTime, $uf2.Length)
try { git log -1 --oneline } catch { }
