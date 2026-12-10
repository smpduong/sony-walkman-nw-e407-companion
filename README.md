# Walkman Companion 2.0

A native macOS (**SwiftUI + zero-dependency Rust**) companion app and CLI for managing music on the **Sony Network Walkman NW-E407** directly on macOS — with **no SonicStage, no Windows, no Wine, no Python, no Java, and no JSymphonic**.

## Highlights
- **4.0 MB standalone `.app` bundle** (zero external Homebrew/Python/JRE dylibs; links Apple system libraries only).
- **Native OpenMG `encID=0x0001` ATRAC3 & ATRAC3plus transfer** — preserves your existing library incrementally without wiping or re-encoding existing tracks.
- **Native MP3 (`encID=0xFFFE`) transfer** — CBR (`32–320 kbps`) and VBR (`V0`) with full `EA3` rolling playback clock (`duration_ms`, `frame_count`, and `TLEN`).
- **Multi-format drag-and-drop import** — accepts `FLAC`, `WAV`, `AIFF`, `M4A/ALAC/AAC`, `MP3`, `OGG`, `Opus`, and unprotected `OMA` with auto-extracted editable metadata (`Title`, `Artist`, `Album`, `Genre`) and configurable `-4 dB` ATRAC headroom trim.
- **Built-in safety & hygiene** — SHA-256 verified full `OMGAUDIO` + `NWWM` backups, live-vs-backup byte comparison, automatic macOS `._*` AppleDouble sidecar cleanup, firmware-exact post-transfer verification (`verify-oma`), in-place 24-byte `SHARE_P_SID` recovery (`resign-sid`), and safe ejection via `diskutil eject`.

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

*(ATRAC3plus `48 kbps` and ATRAC3 `105 kbps` are accepted by NW-E407 firmware but not supported in OMA output by `atracdenc`. Native FLAC/Opus/WAV/AAC/WMA decoding does not exist in NW-E407 firmware; Walkman Companion transcodes them automatically on macOS.)*

## Architecture
- `core/` — Zero-dependency Rust crate (`walkman-cli`, ~524 KB release binary):
  - `src/crypto.rs`: FIPS-46 DES, 3DES-EDE2, DES-CBC, DES-CBC-MAC, SHA-256, EKB `0001001D` unwrap, MP3 `0xFFFE` XOR transform.
  - `src/oma.rs`: OpenMG ATRAC3/ATRAC3plus & MP3 OMA builder, firmware-exact verifier (`verify-oma`), and in-place 24-byte `SHARE_P_SID` re-binder (`resign-sid`).
  - `src/catalog.rs`: Preserving `OMGAUDIO` reader, incremental appender, safe track deleter, SHA-256 backup/verify engine, and `._*` sidecar cleaner.
  - `src/transcode.rs` & `src/device.rs`: `ffmpeg` / macOS `afconvert` + `atracdenc` pipeline, `/Volumes` Walkman auto-discovery, private unit MP3 key lookup, and safe eject.
- `app/` — Native macOS SwiftUI interface (`WalkmanCompanion`, ~1.0 MB arm64 binary) communicating with `walkman-cli` over structured JSON.
- `build_app.sh` — Builds, bundles, ad-hoc signs, and verifies `dist/Walkman Companion.app`.

## Building
Requirements: macOS 14+ (Apple Silicon), Xcode Command Line Tools (`swiftc`), Rust (`cargo`), patched `atracdenc` binary (set `WALKMAN_ATRACDENC=/path/to/atracdenc` if not in the default workspace path), and optionally Homebrew `ffmpeg` for MP3/OGG/Opus support.

```bash
./build_app.sh
open "dist/Walkman Companion.app"
```

## CLI Usage
```bash
CLI="dist/Walkman Companion.app/Contents/Resources/bin/walkman-cli"
"$CLI" devices
"$CLI" inspect "/Volumes/NO NAME/OMGAUDIO"
"$CLI" transfer "/Volumes/NO NAME/OMGAUDIO" --codec plus64 --gain-db -4.0 /path/to/song.flac
"$CLI" transfer "/Volumes/NO NAME/OMGAUDIO" --codec mp3-vbr --gain-db 0.0 /path/to/song.flac
"$CLI" delete "/Volumes/NO NAME/OMGAUDIO" 128 129
"$CLI" backup "/Volumes/NO NAME" /path/to/backup-dir
"$CLI" verify-backup "/Volumes/NO NAME/OMGAUDIO" /path/to/backup-dir/OMGAUDIO
"$CLI" eject "/Volumes/NO NAME"
```

## Privacy & Safety
- Never commits or logs device keys, `DvID`, `SHARE_P_SID`, serial numbers, or personal audio.
- Never flashes or modifies Walkman firmware.
- MP3 `encID=0xFFFE` reads the 4-byte unit key locally at runtime from `<volume>/MP3FM/DvID.dat` or `~/Library/Application Support/WalkmanWorkbench/UnitKeyStore/unit-key.bin`.

See [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md) for open-source attributions.
