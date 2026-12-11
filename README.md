# Walkman Companion 2.0 — Windows Edition (Windows XP SP3 through Windows 11) + macOS

A **zero-driver**, standalone native companion app and CLI for managing music on the **Sony Network Walkman NW-E407** on **Windows XP SP3, Vista, 7, 8, 8.1, 10, 11** (plus macOS) — with **NO Sony SonicStage, NO Sony kernel drivers, NO .NET Framework, NO Java, NO Python, NO Electron, and NO Visual C++ Redistributable**.

> **Zero-Driver Safety Guarantee:** Legacy Sony SonicStage installers ship kernel-level USB/OpenMG filter drivers (`PA_USB`, `PxHelp20`, `OpenMG`) that can prevent modern Windows PCs from booting. Walkman Companion **never installs any driver or service** — it talks to your NW-E407 purely over Windows' built-in USB Mass Storage class driver (`USBSTOR.SYS`) as a normal removable drive (`D:\`, `E:\`, etc.).

## Windows Compatibility Matrix

| Windows Version | Architecture | Recommended Build | PE Subsystem | CRT / Runtimes Required |
|---|---|---|---|---|
| **Windows XP SP3** | 32-bit x86 | `windows-xp-x86` (`WalkmanCompanionWin.exe` + `walkman-cli-xp.exe`) | `5.01` (WinXP) | **None** (system `MSVCRT.dll` + Win32 XP APIs only) |
| **Windows Vista / 7 / 8 / 8.1** | 32-bit or 64-bit | `windows-xp-x86` (or `windows-x64` on 64-bit) | `5.01` / `5.02` | **None** |
| **Windows 10 / 11** | 64-bit x64 | `windows-x64` (`WalkmanCompanionWin.exe` + Rust `walkman-cli.exe` / `walkman-cli-xp.exe`) | `5.02` (x64) | **None** |
| **macOS 14+** | Apple Silicon | `Walkman Companion.app` (SwiftUI + Rust `walkman-cli`) | Mach-O arm64 | **None** (Apple system frameworks only) |

### How Recursive Backward Compatibility Works (XP SP3 → Windows 11)
Modern Rust 1.78+ `std` binaries import Vista/Win7+ kernel symbols (`WaitOnAddress`, `AcquireSRWLockExclusive`, `GetFinalPathNameByHandleW`) and refuse to launch on Windows XP. To support **every Windows release from XP SP3 (2008) through Windows 11**, this branch provides:
1. **Native Win32 C++11 GUI (`windows/gui/main.cpp`)** — ~1.0 MB standalone executable targeting `_WIN32_WINNT=0x0501` and PE subsystem `5.01`. Uses only XP-era Win32 APIs (`CreateThread`, `PostMessageW`, `GetOpenFileNameW`, `SHBrowseForFolderW`, `WC_LISTVIEWW`, `DragAcceptFiles`/`WM_DROPFILES`, and dynamic `GetProcAddress("SetProcessDPIAware")` so XP ignores it cleanly while Vista–11 get crisp DPI scaling).
2. **Zero-Dependency C++11 Core Engine (`windows/core-xp/walkman_cli_xp.cpp`)** — ~1.1 MB standalone CLI implementing 100% 1:1 parity with the Rust core (FIPS-46 DES/3DES-EDE2/DES-CBC-MAC, SHA-256, EKB `0001001D` unwrap, OpenMG `encID=0x0001` ATRAC3/ATRAC3plus, MP3 `encID=0xFFFE` CBR & VBR with NW-E407 rolling clock `EA3[0x24..0x2C]` + `TLEN`, preserving `OMGAUDIO` append/delete, `verify-oma`, `resign-sid`, SHA-256 backup/verify, and Win32 `DeviceIoControl` `FSCTL_LOCK_VOLUME` / `FSCTL_DISMOUNT_VOLUME` / `IOCTL_STORAGE_EJECT_MEDIA` safe eject). Uses `advapi32!SystemFunction036` (`RtlGenRandom`) instead of Vista+ `bcrypt.dll`, avoids `std::thread`/`std::filesystem`, and passes strict CI PE import auditing against `MSVCRT.dll` + pure XP `KERNEL32.dll`.
3. **Native Rust Core (`core/`)** — Ported to Windows 10/11 (`GetLogicalDrives`, `GetDiskFreeSpaceExW`, `GetVolumeInformationW`, `RtlGenRandom`, `DeviceIoControl` safe eject, `CREATE_NO_WINDOW` hidden child processes) alongside macOS.

## Hardware-Verified Codec Matrix (Sony NW-E407)

| Codec | Bitrate | Container / Encryption | Hardware Playback Status |
|---|---|---|---|
| **ATRAC3plus** | `64 kbps` | OpenMG `encID=0x0001` | **Verified** (rolling timestamp) |
| **ATRAC3plus** | `256 kbps` | OpenMG `encID=0x0001` | **Verified** (rolling timestamp) |
| **ATRAC3plus** | `352 kbps` *(unofficial)* | OpenMG `encID=0x0001` | **Verified** (rolling timestamp) |
| **ATRAC3** | `66 kbps (LP4)` | OpenMG `encID=0x0001` | **Verified** (rolling timestamp) |
| **ATRAC3** | `132 kbps (LP2)` | OpenMG `encID=0x0001` | **Verified** (rolling timestamp) |
| **MP3 CBR (44.1 kHz)** | `32 / 64 / 96 / 128 / 192 / 256 / 320 kbps` | `encID=0xFFFE` (unit key) | **Verified** (rolling timestamp) |
| **MP3 VBR (44.1 kHz)** | `V0` (~245 kbps avg) | `encID=0xFFFE` (unit key) | **Verified** (rolling timestamp) |

## Companion Binaries (`atracdenc.exe` & `ffmpeg.exe`)
Place optional helper binaries in the **same folder** as `WalkmanCompanionWin.exe` (or on `PATH`, or via `WALKMAN_ATRACDENC` / `WALKMAN_FFMPEG`):
- **`atracdenc.exe`** (patched with `patches/atracdenc-64k-256k.patch`): Required for encoding ATRAC3plus (`64`/`256`/`352 kbps`) and ATRAC3 (`LP2`/`LP4`). Automatically built by GitHub Actions CI for both XP x86 and x64!
- **`ffmpeg.exe`** *(optional)*: Required for transcoding `FLAC`, `M4A/AAC/ALAC`, `OGG`, `Opus`, `WMA`, or re-encoding MP3 bitrates.
  - On **Windows 10/11**, any standard static `ffmpeg.exe` works.
  - On **Windows XP SP3**, use a Windows XP-compatible 32-bit static FFmpeg build (e.g., FFmpeg 4.x/5.x XP build). Direct 44.1 kHz stereo `.wav` (for ATRAC), compliant `.mp3`, and unprotected `.oma` inputs work even without `ffmpeg.exe`!

## Building on Windows

### Option A — Automated GitHub Actions Builds (Recommended for Pure XP `MSVCRT.dll`)
Every push to the `windows` branch runs `.github/workflows/build-windows.yml` and produces two ready-to-run artifacts:
- `WalkmanCompanion-Windows-XP-to-11-x86` (compiled with MSYS2 `MINGW32` against pure `MSVCRT.dll`, verified by automated `objdump -p` XP import gate!)
- `WalkmanCompanion-Windows-10-11-x64` (64-bit GUI + Rust `walkman-cli.exe` + C++ `walkman-cli-xp.exe`)

### Option B — Local Build on Windows (PowerShell + MSYS2)
```powershell
powershell -ExecutionPolicy Bypass -File .\windows\build_windows.ps1
```

### Option C — Cross-Compile from macOS or Linux (`mingw-w64`)
```bash
./windows/build_mingw.sh
```
*(Note: Ubuntu/Debian `g++-mingw-w64-i686` and MSYS2 `MINGW32` link pure `MSVCRT.dll` for Windows XP SP3; Homebrew `mingw-w64` 14+ on macOS links UCRT `api-ms-win-crt-*`.)*

## Windows CLI Usage
```cmd
walkman-cli-xp.exe devices
walkman-cli-xp.exe inspect "E:\OMGAUDIO"
walkman-cli-xp.exe transfer "E:\OMGAUDIO" --codec plus256 --gain-db -4.0 "C:\Music\song.flac"
walkman-cli-xp.exe transfer "E:\OMGAUDIO" --codec mp3-vbr --gain-db 0.0 "C:\Music\song.flac"
walkman-cli-xp.exe delete "E:\OMGAUDIO" 128 129
walkman-cli-xp.exe backup "E:\" "C:\WalkmanBackup"
walkman-cli-xp.exe verify-backup "E:\OMGAUDIO" "C:\WalkmanBackup\OMGAUDIO"
walkman-cli-xp.exe eject "E:\"
```

## Privacy & Safety
- Never installs Sony drivers, kernel extensions, or background services.
- Never commits or logs device keys, `DvID`, `SHARE_P_SID`, serial numbers, or personal audio.
- Never flashes or modifies Walkman firmware.
- MP3 `encID=0xFFFE` reads the 4-byte unit key locally at runtime from `<drive>:\MP3FM\DvID.dat` or `%APPDATA%\WalkmanWorkbench\UnitKeyStore\unit-key.bin`.

See [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md) for open-source attributions.
