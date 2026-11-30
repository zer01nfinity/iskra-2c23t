#!/bin/bash
# Cross-builds the Windows x86_64 release from macOS or Linux with cargo-xwin
# (downloads the MSVC CRT and Windows SDK headers on first use) and packs
# OpenScope-<version>-windows-x86_64.zip. No driver is needed: Windows 10+
# binds the meter's USB serial port to usbser.sys by itself.
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH="$HOME/.rustup/toolchains/stable-$(uname -m | sed 's/arm64/aarch64/')-$( [ "$(uname)" = Darwin ] && echo apple-darwin || echo unknown-linux-gnu)/bin:$HOME/.cargo/bin:$PATH"
VERSION=$(sed -n 's/^version = "\(.*\)"/\1/p' Cargo.toml | head -1)
OUT="target/dist"
cargo xwin build --release -p openscope --target x86_64-pc-windows-msvc
STAGE="$OUT/OpenScope-$VERSION-windows-x86_64"
rm -rf "$STAGE" && mkdir -p "$STAGE"
cp target/x86_64-pc-windows-msvc/release/openscope.exe "$STAGE/OpenScope.exe"
cat > "$STAGE/README.txt" <<TXT
OpenScope $VERSION for Windows 10/11 (x86_64)

Run OpenScope.exe (demo meter: OpenScope.exe --demo). The tray icon shows the
reading in its tooltip; click it for the widget. Flashing the meter asks for
administrator rights (UAC).
TXT
(cd "$OUT" && rm -f "OpenScope-$VERSION-windows-x86_64.zip" && zip -qr "OpenScope-$VERSION-windows-x86_64.zip" "OpenScope-$VERSION-windows-x86_64")
echo "✓ $OUT/OpenScope-$VERSION-windows-x86_64.zip"
