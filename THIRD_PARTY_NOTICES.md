# Third-Party Notices

Walkman Companion 2.0 integrates or references the following open-source projects:

## 1. atracdenc
- **Project:** `atracdenc` (ATRAC1 / ATRAC3 / ATRAC3plus encoder)
- **License:** MIT License (with portions under LGPL/BSD as documented in upstream `atracdenc`)
- **Usage:** Invoked as an external CLI binary (`atracdenc`) for encoding 44.1 kHz stereo WAV streams into unprotected ATRAC3 (`LP4` 66 kbps, `LP2` 132 kbps) and ATRAC3plus (`64`, `256`, `352` kbps) OMA frames.
- **Note:** Bundled `.app` builds use a patched `atracdenc` binary that enables `64 kbps` (`376 B` frame) and `256 kbps` (`1488 B` frame) ATRAC3plus bit budgets in addition to upstream defaults.

## 2. FFmpeg (`libavformat/omadec.c`)
- **Project:** FFmpeg (`omadec.c`)
- **License:** LGPL-2.1-or-later
- **Usage:** Public `LEAF_TABLE` constants used in `core/src/crypto.rs` for unwrapping the standard Sony OpenMG EKB `0001001D.DAT` during device interoperability packaging. Optional external `ffmpeg`/`ffprobe` binaries are also invoked at runtime for tag probing, multi-format decoding (falling back to macOS `/usr/bin/afconvert`), and LAME MP3 encoding.
