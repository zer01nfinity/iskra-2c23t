#!/bin/bash
# Builds "OpenScope Desktop.app" from the Electron runtime already in
# node_modules (no extra downloads), ad-hoc signs it and, with --install,
# copies it to /Applications.  Run from apps/desktop: npm run package:mac
set -euo pipefail
cd "$(dirname "$0")/.."

NAME="OpenScope Desktop"
ID="ua.openscope.desktop"
VERSION=$(node -p "require('./package.json').version")
OUT="build"
APP="$OUT/$NAME.app"
SRC="node_modules/electron/dist/Electron.app"

[ -d "$SRC" ] || { echo "Electron runtime missing: run npm install first" >&2; exit 1; }

echo "→ bundle $NAME $VERSION"
rm -rf "$APP"
mkdir -p "$OUT"
ditto "$SRC" "$APP"
rm -f "$APP/Contents/Resources/default_app.asar"

RES="$APP/Contents/Resources/app"
mkdir -p "$RES"
cp package.json main.js preload.js preload-mini.js preload-tray.js "$RES/"
ditto main "$RES/main"
ditto renderer "$RES/renderer"

echo "→ icon"
ICONSET="$OUT/AppIcon.iconset"
rm -rf "$ICONSET" && mkdir -p "$ICONSET"
python3 scripts/make_icon.py "$OUT/icon_1024.png"
for s in 16 32 128 256 512; do
  sips -z $s $s "$OUT/icon_1024.png" --out "$ICONSET/icon_${s}x${s}.png" >/dev/null
  sips -z $((s * 2)) $((s * 2)) "$OUT/icon_1024.png" --out "$ICONSET/icon_${s}x${s}@2x.png" >/dev/null
done
iconutil -c icns "$ICONSET" -o "$APP/Contents/Resources/electron.icns"

PLIST="$APP/Contents/Info.plist"
/usr/libexec/PlistBuddy -c "Set :CFBundleName $NAME" "$PLIST"
/usr/libexec/PlistBuddy -c "Set :CFBundleDisplayName $NAME" "$PLIST" 2>/dev/null ||
  /usr/libexec/PlistBuddy -c "Add :CFBundleDisplayName string $NAME" "$PLIST"
/usr/libexec/PlistBuddy -c "Set :CFBundleIdentifier $ID" "$PLIST"
/usr/libexec/PlistBuddy -c "Set :CFBundleShortVersionString $VERSION" "$PLIST"
/usr/libexec/PlistBuddy -c "Set :CFBundleVersion $VERSION" "$PLIST"
/usr/libexec/PlistBuddy -c "Delete :LSApplicationCategoryType" "$PLIST" 2>/dev/null || true
/usr/libexec/PlistBuddy -c "Add :LSApplicationCategoryType string public.app-category.developer-tools" "$PLIST"

echo "→ ad-hoc signature"
codesign --force --deep --sign - "$APP" 2>&1 | grep -v "replacing existing signature" || true
codesign --verify --deep "$APP"

if [ "${1:-}" = "--install" ]; then
  echo "→ install to /Applications"
  osascript -e "tell application \"$NAME\" to quit" 2>/dev/null || true
  rm -rf "/Applications/$NAME.app"
  ditto "$APP" "/Applications/$NAME.app"
  echo "✓ /Applications/$NAME.app"
else
  echo "✓ $(pwd)/$APP"
fi
