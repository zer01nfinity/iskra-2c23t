#!/bin/bash
# Builds OpenScope.app for macOS: a universal (Apple silicon + Intel) release
# binary in a bundle with the icon and an ad-hoc signature. With --install it
# replaces /Applications/OpenScope.app. Needs rustup with the
# aarch64-apple-darwin and x86_64-apple-darwin targets and Xcode's command
# line tools (lipo, sips, iconutil, codesign).
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH="$HOME/.rustup/toolchains/stable-$(uname -m | sed 's/arm64/aarch64/')-apple-darwin/bin:$PATH"

NAME="OpenScope"
ID="ua.openscope.app"
VERSION=$(sed -n 's/^version = "\(.*\)"/\1/p' Cargo.toml | head -1)
BUILD=$(git rev-list --count HEAD 2>/dev/null || echo 1)
OUT="target/dist"
APP="$OUT/$NAME.app"

echo "→ cargo build (release, arm64 + x86_64)"
for t in aarch64-apple-darwin x86_64-apple-darwin; do
  MACOSX_DEPLOYMENT_TARGET=11.0 cargo build --release -p openscope --target "$t"
done

echo "→ bundle"
rm -rf "$APP"
mkdir -p "$APP/Contents/MacOS" "$APP/Contents/Resources"
lipo -create -output "$APP/Contents/MacOS/$NAME" \
  target/aarch64-apple-darwin/release/openscope target/x86_64-apple-darwin/release/openscope
strip -x "$APP/Contents/MacOS/$NAME"

ICONSET="$OUT/AppIcon.iconset"
if [ ! -f "$OUT/AppIcon.icns" ] || [ packaging/make_icon.py -nt "$OUT/AppIcon.icns" ]; then
  echo "→ icon"
  rm -rf "$ICONSET" && mkdir -p "$ICONSET"
  python3 packaging/make_icon.py "$OUT/icon_1024.png"
  for s in 16 32 128 256 512; do
    sips -z $s $s "$OUT/icon_1024.png" --out "$ICONSET/icon_${s}x${s}.png" >/dev/null
    sips -z $((s * 2)) $((s * 2)) "$OUT/icon_1024.png" --out "$ICONSET/icon_${s}x${s}@2x.png" >/dev/null
  done
  iconutil -c icns "$ICONSET" -o "$OUT/AppIcon.icns"
fi
cp "$OUT/AppIcon.icns" "$APP/Contents/Resources/AppIcon.icns"

cat > "$APP/Contents/Info.plist" <<PLIST
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
  <key>CFBundleName</key><string>$NAME</string>
  <key>CFBundleDisplayName</key><string>$NAME</string>
  <key>CFBundleIdentifier</key><string>$ID</string>
  <key>CFBundleExecutable</key><string>$NAME</string>
  <key>CFBundleIconFile</key><string>AppIcon</string>
  <key>CFBundlePackageType</key><string>APPL</string>
  <key>CFBundleShortVersionString</key><string>$VERSION</string>
  <key>CFBundleVersion</key><string>$BUILD</string>
  <key>LSMinimumSystemVersion</key><string>11.0</string>
  <key>LSApplicationCategoryType</key><string>public.app-category.developer-tools</string>
  <key>NSHighResolutionCapable</key><true/>
  <key>NSLocalNetworkUsageDescription</key>
  <string>OpenScope can serve readings over SCPI, the HTTP API and MQTT on your network.</string>
</dict>
</plist>
PLIST

echo "→ ad-hoc signature"
codesign --force --deep --sign - "$APP"
(cd "$OUT" && rm -f "$NAME-macos.zip" && ditto -c -k --keepParent "$NAME.app" "$NAME-$VERSION-macos.zip")

if [ "${1:-}" = "--install" ]; then
  echo "→ install"
  osascript -e "tell application \"$NAME\" to quit" 2>/dev/null || true
  pkill -x "$NAME" 2>/dev/null || true
  rm -rf "/Applications/$NAME.app"
  ditto "$APP" "/Applications/$NAME.app"
  echo "✓ /Applications/$NAME.app"
else
  echo "✓ $(pwd)/$APP"
fi
