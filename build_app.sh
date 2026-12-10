#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "$0")" && pwd)"
WORKSPACE="$(cd "$ROOT/.." && pwd)"
APP="$ROOT/dist/Walkman Companion.app"
ATRACDENC_SRC="${WALKMAN_ATRACDENC:-$WORKSPACE/output/companion-v0.91.1-2026-10-24/App/Walkman Companion 0.91.1.app/Contents/Resources/WalkmanWorkbenchRuntime/bin/atracdenc}"
if [ ! -f "$ATRACDENC_SRC" ]; then
  echo "Error: atracdenc binary not found. Set WALKMAN_ATRACDENC=/path/to/atracdenc" >&2
  exit 1
fi

echo "[1/4] Building Rust core engine (walkman-cli)..."
cargo build --release --manifest-path "$ROOT/core/Cargo.toml"

echo "[2/4] Staging .app bundle..."
rm -rf "$APP"
mkdir -p "$APP/Contents/MacOS" "$APP/Contents/Resources/bin"
cp "$ROOT/app/Info.plist" "$APP/Contents/Info.plist"
cp "$ROOT/core/target/release/walkman-cli" "$APP/Contents/Resources/bin/walkman-cli"
cp "$ATRACDENC_SRC" "$APP/Contents/Resources/bin/atracdenc"
chmod +x "$APP/Contents/Resources/bin/walkman-cli" "$APP/Contents/Resources/bin/atracdenc"

echo "[3/4] Compiling native SwiftUI app..."
mkdir -p /tmp/walkman-swift-module-cache
swiftc -O -parse-as-library \
  -module-cache-path /tmp/walkman-swift-module-cache \
  -target arm64-apple-macosx14.0 \
  "$ROOT/app/Sources/Models.swift" \
  "$ROOT/app/Sources/WalkmanBridge.swift" \
  "$ROOT/app/Sources/AppState.swift" \
  "$ROOT/app/Sources/Views.swift" \
  "$ROOT/app/Sources/WalkmanCompanionApp.swift" \
  -o "$APP/Contents/MacOS/WalkmanCompanion"

echo "[4/4] Ad-hoc signing and verifying bundle..."
codesign --force --deep --sign - "$APP"
codesign --verify --deep --strict "$APP"

echo ""
echo "=== Build Complete ==="
du -sh "$APP"
ls -lh "$APP/Contents/MacOS/WalkmanCompanion" "$APP/Contents/Resources/bin/"*
echo ""
echo "=== Dynamic Library Check (must be system frameworks/libs only) ==="
otool -L "$APP/Contents/MacOS/WalkmanCompanion" "$APP/Contents/Resources/bin/walkman-cli" "$APP/Contents/Resources/bin/atracdenc"
