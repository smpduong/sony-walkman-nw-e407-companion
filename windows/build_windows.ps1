# Native Windows build script for Walkman Companion 2.0 (Windows XP SP3 through Windows 11)
# Supports:
#   - MSYS2 MINGW32 (32-bit x86, pure MSVCRT.dll — runs on Windows XP SP3 through Windows 11)
#   - MSYS2 MINGW64 (64-bit x64 — runs on Windows 7/8/10/11 x64)
#   - Rust cargo (native 64-bit Windows 10/11 walkman-cli.exe)
#
# Usage:
#   powershell -ExecutionPolicy Bypass -File .\windows\build_windows.ps1

$ErrorActionPreference = "Stop"
$Root = Split-Path -Parent (Split-Path -Parent $MyInvocation.MyCommand.Path)
$DistXp = Join-Path $Root "dist\windows-xp-x86"
$Dist64 = Join-Path $Root "dist\windows-x64"
New-Item -ItemType Directory -Force -Path $DistXp | Out-Null
New-Item -ItemType Directory -Force -Path $Dist64 | Out-Null

function Test-Tool($name) {
    return $null -ne (Get-Command $name -ErrorAction SilentlyContinue)
}

# 1. Build native Rust walkman-cli.exe for Windows 10/11 x64 (if cargo is installed)
if (Test-Tool "cargo") {
    Write-Host "=== Building Rust walkman-cli.exe (Windows 10/11 native) ==="
    Push-Location (Join-Path $Root "core")
    try {
        cargo build --release
        Copy-Item -Force "target\release\walkman-cli.exe" (Join-Path $Dist64 "walkman-cli.exe")
        & (Join-Path $Dist64 "walkman-cli.exe") selftest
    } finally {
        Pop-Location
    }
}

# 2. Build Windows XP SP3 -> Windows 11 C++11 core + Win32 GUI (prefers MSYS2 MINGW32 for pure MSVCRT.dll)
$Msys32Gpp = "C:\msys64\mingw32\bin\g++.exe"
$Msys32Windres = "C:\msys64\mingw32\bin\windres.exe"
if (Test-Path $Msys32Gpp) {
    Write-Host "=== Building 32-bit Windows XP SP3 -> Windows 11 (MSYS2 MINGW32, pure MSVCRT.dll) ==="
    & $Msys32Gpp -std=c++11 -O2 -Wall -Wextra -D_WIN32_WINNT=0x0501 -DWINVER=0x0501 `
        "-Wl,--subsystem,console:5.01" -static -static-libgcc -static-libstdc++ -s `
        -o (Join-Path $DistXp "walkman-cli-xp.exe") `
        (Join-Path $Root "windows\core-xp\walkman_cli_xp.cpp") -ladvapi32

    $ResObj = Join-Path $DistXp "resource.o"
    & $Msys32Windres (Join-Path $Root "windows\gui\resource.rc") -O coff -o $ResObj
    & $Msys32Gpp -std=c++11 -O2 -Wall -Wextra -D_WIN32_WINNT=0x0501 -DWINVER=0x0501 -D_WIN32_IE=0x0600 `
        -municode -mwindows "-Wl,--subsystem,windows:5.01" -static -static-libgcc -static-libstdc++ -s `
        -o (Join-Path $DistXp "WalkmanCompanionWin.exe") `
        (Join-Path $Root "windows\gui\main.cpp") $ResObj `
        -lcomctl32 -lcomdlg32 -lshell32 -lole32 -lgdi32 -luser32
    Remove-Item -Force $ResObj

    Write-Host "=== Running walkman-cli-xp.exe selftest ==="
    & (Join-Path $DistXp "walkman-cli-xp.exe") selftest
}

# 3. Build 64-bit Windows C++11 core + Win32 GUI (MSYS2 MINGW64 or PATH g++)
$Msys64Gpp = "C:\msys64\mingw64\bin\g++.exe"
$Msys64Windres = "C:\msys64\mingw64\bin\windres.exe"
if (Test-Path $Msys64Gpp) {
    Write-Host "=== Building 64-bit Windows (MSYS2 MINGW64) ==="
    & $Msys64Gpp -std=c++11 -O2 -Wall -Wextra -D_WIN32_WINNT=0x0501 -DWINVER=0x0501 `
        "-Wl,--subsystem,console:5.02" -static -static-libgcc -static-libstdc++ -s `
        -o (Join-Path $Dist64 "walkman-cli-xp.exe") `
        (Join-Path $Root "windows\core-xp\walkman_cli_xp.cpp") -ladvapi32

    $ResObj64 = Join-Path $Dist64 "resource.o"
    & $Msys64Windres (Join-Path $Root "windows\gui\resource.rc") -O coff -o $ResObj64
    & $Msys64Gpp -std=c++11 -O2 -Wall -Wextra -D_WIN32_WINNT=0x0501 -DWINVER=0x0501 -D_WIN32_IE=0x0600 `
        -municode -mwindows "-Wl,--subsystem,windows:5.02" -static -static-libgcc -static-libstdc++ -s `
        -o (Join-Path $Dist64 "WalkmanCompanionWin.exe") `
        (Join-Path $Root "windows\gui\main.cpp") $ResObj64 `
        -lcomctl32 -lcomdlg32 -lshell32 -lole32 -lgdi32 -luser32
    Remove-Item -Force $ResObj64

    Write-Host "=== Running 64-bit walkman-cli-xp.exe selftest ==="
    & (Join-Path $Dist64 "walkman-cli-xp.exe") selftest
}

Write-Host "=== Build finished! Output folders: ==="
Write-Host "  XP SP3 - Windows 11 (x86): $DistXp"
Write-Host "  Windows 10/11 (x64):       $Dist64"
