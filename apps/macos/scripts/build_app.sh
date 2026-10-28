#!/bin/bash
# Builds OpenScope.app (SwiftPM release build, bundle, icon, ad-hoc
# signature). With --install it replaces /Applications/OpenScope.app.
# Needs Xcode or the Command Line Tools; nothing is downloaded.
set -euo pipefail
cd "$(dirname "$0")/.."

NAME="OpenScope"
ID="ua.openscope.app"
VERSION="1.0"
BUILD=$(git rev-list --count HEAD 2>/dev/null || echo 1)
APP="build/$NAME.app"

echo "→ swift build (release)"
swift build -c release --product OpenScope
BIN="$(swift build -c release --show-bin-path)/OpenScope"

echo "→ bundle"
rm -rf "$APP"
mkdir -p "$APP/Contents/MacOS" "$APP/Contents/Resources"
cp "$BIN" "$APP/Contents/MacOS/$NAME"

ICONSET="build/AppIcon.iconset"
if [ ! -f build/AppIcon.icns ] || [ scripts/make_icon.py -nt build/AppIcon.icns ]; then
  echo "→ icon"
  rm -rf "$ICONSET" && mkdir -p "$ICONSET"
  python3 scripts/make_icon.py build/icon_1024.png
  for s in 16 32 128 256 512; do
    sips -z $s $s build/icon_1024.png --out "$ICONSET/icon_${s}x${s}.png" >/dev/null
    sips -z $((s * 2)) $((s * 2)) build/icon_1024.png --out "$ICONSET/icon_${s}x${s}@2x.png" >/dev/null
  done
  iconutil -c icns "$ICONSET" -o build/AppIcon.icns
fi
cp build/AppIcon.icns "$APP/Contents/Resources/AppIcon.icns"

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
  <key>LSMinimumSystemVersion</key><string>14.0</string>
  <key>LSApplicationCategoryType</key><string>public.app-category.developer-tools</string>
  <key>NSHighResolutionCapable</key><true/>
  <key>NSLocalNetworkUsageDescription</key>
  <string>OpenScope може віддавати показання по SCPI, HTTP API і MQTT у твоїй мережі.</string>
</dict>
</plist>
PLIST

echo "→ ad-hoc signature"
codesign --force --deep --sign - "$APP"

if [ "${1:-}" = "--install" ]; then
  echo "→ install"
  osascript -e "tell application \"$NAME\" to quit" 2>/dev/null || true
  rm -rf "/Applications/$NAME.app"
  ditto "$APP" "/Applications/$NAME.app"
  echo "✓ /Applications/$NAME.app"
else
  echo "✓ $(pwd)/$APP"
fi
