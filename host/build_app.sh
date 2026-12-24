#!/bin/bash
# Makes "build/pacchetto/Shot Client.app", to be dragged into Applications. Usage: ./build_app.sh [picture for the icon]
# Do not open it from here: macOS protects apps that have been opened, and the script could no longer replace it.
set -euo pipefail
cd "$(dirname "$0")"
APP="build/pacchetto/Shot Client.app"
swift build -c release --product DGRApp
rm -rf "$APP"
mkdir -p "$APP/Contents/MacOS" "$APP/Contents/Resources"
cp App/Info.plist "$APP/Contents/"
cp .build/release/DGRApp "$APP/Contents/MacOS/"
swift App/icon.swift build/AppIcon.iconset "$@"
iconutil -c icns build/AppIcon.iconset -o "$APP/Contents/Resources/AppIcon.icns"
# Signed for this Mac only. macOS ties the permissions to the exact build: after an update they must be given again.
# An Apple certificate in SIGN keeps them, but it must not be revoked, or macOS moves the app to the Trash.
codesign --force --sign "${SIGN:--}" "$APP"
echo "Made: $APP"
