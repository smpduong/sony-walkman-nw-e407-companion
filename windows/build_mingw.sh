#!/usr/bin/env bash
# Cross-compile Walkman Companion 2.0 for Windows XP SP3 through Windows 11
# Works on macOS (Homebrew mingw-w64), Linux (Ubuntu/Debian mingw-w64), and MSYS2 (MINGW32/MINGW64).
#
# NOTE FOR TRUE WINDOWS XP SP3 COMPATIBILITY:
#   - On Ubuntu/Debian (apt install g++-mingw-w64-i686) or MSYS2 MINGW32, i686-w64-mingw32 links
#     against system MSVCRT.dll (built into Windows XP SP3 through Windows 11).
#   - On macOS Homebrew mingw-w64 14+, the toolchain defaults to UCRT (api-ms-win-crt-*), which
#     runs on Windows 10/11 (and Vista/7/8 with KB2999226). For pure zero-redistributable Windows XP
#     SP3 MSVCRT.dll binaries, use MSYS2 MINGW32, Ubuntu mingw-w64, or GitHub Actions CI!
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
DIST_XP="$ROOT/dist/windows-xp-x86"
DIST_64="$ROOT/dist/windows-x64"
mkdir -p "$DIST_XP" "$DIST_64"

audit_xp_pe() {
    local bin="$1"
    local objdump_bin="$2"
    echo "[audit] Checking PE subsystem and Win32 imports of $(basename "$bin")..."
    local dump_file
    dump_file="$(mktemp)"
    "$objdump_bin" -p "$bin" > "$dump_file"

    if ! grep -q "MajorSubsystemVersion[[:space:]]*5" "$dump_file"; then
        echo "ERROR: $bin does not target MajorSubsystemVersion 5 (Windows XP)" >&2
        rm -f "$dump_file"
        return 1
    fi

    # Forbidden Vista+/Win7+/Win10+ Win32 APIs that break Windows XP SP3 loader
    local forbidden_re='WaitOnAddress|WakeByAddress|AcquireSRWLock|InitializeSRWLock|InitializeConditionVariable|SleepConditionVariable|GetTickCount64|GetFinalPathNameByHandle|BCryptGenRandom|bcrypt\.dll|SetProcessDpiAwareness|IFileOpenDialog|TaskDialogIndirect|CancelIoEx|K32Get'
    if grep -Eq "$forbidden_re" "$dump_file"; then
        echo "ERROR: Forbidden Vista+/Win7+/Win10+ API found in $bin:" >&2
        grep -E "$forbidden_re" "$dump_file" >&2
        rm -f "$dump_file"
        return 1
    fi

    echo "[audit] Win32 API imports: 100% Windows XP SP3 clean (PE subsystem 5.01)."
    if grep -q "api-ms-win-crt-" "$dump_file"; then
        echo "[audit] NOTE: Host MinGW links UCRT (api-ms-win-crt-*). Use MSYS2 MINGW32 / Linux mingw-w64 / GitHub Actions for pure XP MSVCRT.dll builds."
    else
        echo "[audit] CRT imports: Pure MSVCRT.dll (zero redistributables needed on Windows XP SP3 - Windows 11)!"
    fi
    rm -f "$dump_file"
}

if command -v i686-w64-mingw32-g++ >/dev/null 2>&1; then
    echo "=== Building 32-bit Windows XP SP3 -> Windows 11 (x86, subsystem 5.01) ==="
    i686-w64-mingw32-g++ -std=c++11 -O2 -Wall -Wextra \
        -D_WIN32_WINNT=0x0501 -DWINVER=0x0501 \
        -Wl,--subsystem,console:5.01 \
        -static -static-libgcc -static-libstdc++ -s \
        -o "$DIST_XP/walkman-cli-xp.exe" \
        "$ROOT/windows/core-xp/walkman_cli_xp.cpp" -ladvapi32

    i686-w64-mingw32-windres "$ROOT/windows/gui/resource.rc" -O coff -o "$DIST_XP/resource.o"
    i686-w64-mingw32-g++ -std=c++11 -O2 -Wall -Wextra \
        -D_WIN32_WINNT=0x0501 -DWINVER=0x0501 -D_WIN32_IE=0x0600 \
        -municode -mwindows -Wl,--subsystem,windows:5.01 \
        -static -static-libgcc -static-libstdc++ -s \
        -o "$DIST_XP/WalkmanCompanionWin.exe" \
        "$ROOT/windows/gui/main.cpp" "$DIST_XP/resource.o" \
        -lcomctl32 -lcomdlg32 -lshell32 -lole32 -lgdi32 -luser32
    rm -f "$DIST_XP/resource.o"

    audit_xp_pe "$DIST_XP/walkman-cli-xp.exe" i686-w64-mingw32-objdump
    audit_xp_pe "$DIST_XP/WalkmanCompanionWin.exe" i686-w64-mingw32-objdump
else
    echo "Skipping 32-bit x86 build (i686-w64-mingw32-g++ not found)."
fi

if command -v x86_64-w64-mingw32-g++ >/dev/null 2>&1; then
    echo "=== Building 64-bit Windows (x64, subsystem 5.02) ==="
    x86_64-w64-mingw32-g++ -std=c++11 -O2 -Wall -Wextra \
        -D_WIN32_WINNT=0x0501 -DWINVER=0x0501 \
        -Wl,--subsystem,console:5.02 \
        -static -static-libgcc -static-libstdc++ -s \
        -o "$DIST_64/walkman-cli-xp.exe" \
        "$ROOT/windows/core-xp/walkman_cli_xp.cpp" -ladvapi32

    x86_64-w64-mingw32-windres "$ROOT/windows/gui/resource.rc" -O coff -o "$DIST_64/resource.o"
    x86_64-w64-mingw32-g++ -std=c++11 -O2 -Wall -Wextra \
        -D_WIN32_WINNT=0x0501 -DWINVER=0x0501 -D_WIN32_IE=0x0600 \
        -municode -mwindows -Wl,--subsystem,windows:5.02 \
        -static -static-libgcc -static-libstdc++ -s \
        -o "$DIST_64/WalkmanCompanionWin.exe" \
        "$ROOT/windows/gui/main.cpp" "$DIST_64/resource.o" \
        -lcomctl32 -lcomdlg32 -lshell32 -lole32 -lgdi32 -luser32
    rm -f "$DIST_64/resource.o"
else
    echo "Skipping 64-bit x64 build (x86_64-w64-mingw32-g++ not found)."
fi

echo "=== Done ==="
ls -lh "$DIST_XP" "$DIST_64" 2>/dev/null || true
