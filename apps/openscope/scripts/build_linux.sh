#!/bin/bash
# Builds the Linux x86_64 release in a Docker container (Debian, glibc 2.36,
# so it runs on current distributions) and packs openscope-<version>-linux-x86_64.tar.gz
# with the binary, the .desktop entry, the icon and the udev rule.
set -euo pipefail
cd "$(dirname "$0")/.."
VERSION=$(sed -n 's/^version = "\(.*\)"/\1/p' Cargo.toml | head -1)
OUT="target/dist"
mkdir -p "$OUT"
docker run --rm --platform linux/amd64 \
  -v "$(pwd)/../..":/src -w /src/apps/openscope \
  -v openscope-cargo:/usr/local/cargo/registry \
  -e CARGO_TARGET_DIR=/src/apps/openscope/target/linux \
  rust:1-bookworm bash -c '
    apt-get update -qq && apt-get install -y -qq libudev-dev libgtk-3-dev libxdo-dev libayatana-appindicator3-dev >/dev/null &&
    cargo build --release -p openscope && strip target/linux/release/openscope'
STAGE="$OUT/openscope-$VERSION-linux-x86_64"
rm -rf "$STAGE" && mkdir -p "$STAGE"
cp target/linux/release/openscope "$STAGE/"
cp packaging/openscope.desktop packaging/60-openscope.rules "$STAGE/"
cp packaging/icon.png "$STAGE/openscope.png"
cat > "$STAGE/README.txt" <<TXT
OpenScope $VERSION for Linux (x86_64)

Run:            ./openscope            (demo meter: ./openscope --demo)
Serial access:  sudo cp 60-openscope.rules /etc/udev/rules.d/ && sudo udevadm control --reload && sudo udevadm trigger
Menu entry:     cp openscope.desktop ~/.local/share/applications/ ; cp openscope.png ~/.local/share/icons/
Tray:           needs AppIndicator support (GNOME: the "AppIndicator and KStatusNotifierItem" extension).
Needs:          libgtk-3, libayatana-appindicator3, libxdo, libudev (usually installed).
TXT
tar -C "$OUT" -czf "$OUT/openscope-$VERSION-linux-x86_64.tar.gz" "openscope-$VERSION-linux-x86_64"
echo "✓ $OUT/openscope-$VERSION-linux-x86_64.tar.gz"
