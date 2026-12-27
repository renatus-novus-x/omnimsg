#!/bin/sh
# Assemble omnimsg.app (macOS GUI bundle) and ad-hoc sign it.
#
# Usage: sh packaging/macos/make_app.sh <omnimsg-gui binary> \
#          <version> <output .app path>
#
# <version> is the release version without a leading "v"
# (e.g. 0.1.5). Anything that is not a dotted number (a commit
# SHA from a rehearsal build, say) becomes 0.0.0 in the bundle.
#
# Run from the repository root on macOS: uses iconutil, sips,
# plutil and codesign. The icon is generated from assets/PNG/;
# the Info.plist comes from packaging/macos/Info.plist.
#
# The bundle is ad-hoc signed (no Developer ID, no
# notarization), so a downloaded copy needs right-click > Open
# on first launch. The ad-hoc signature changes every build,
# which voids any macOS firewall allowance for the previous
# build; that is expected.
set -eu

gui_binary=$1
version=$2
app=$3

case "$version" in
  [0-9]*.[0-9]*.[0-9]*) ;;
  *) version=0.0.0 ;;
esac

rm -rf "$app"
mkdir -p "$app/Contents/MacOS" "$app/Contents/Resources"
cp "$gui_binary" "$app/Contents/MacOS/omnimsg-gui"
chmod +x "$app/Contents/MacOS/omnimsg-gui"
sed "s/@VERSION@/$version/g" packaging/macos/Info.plist \
  > "$app/Contents/Info.plist"
plutil -lint "$app/Contents/Info.plist"

# Build the .icns from the PNG set. iconutil wants an iconset
# with these exact names; @2x entries reuse the next size up.
# There is no 1024px source, so icon_512x512@2x is upscaled
# from the 512px PNG with sips.
iconset=$(mktemp -d)/omnimsg.iconset
mkdir -p "$iconset"
cp assets/PNG/omnimsg-16x16.png   "$iconset/icon_16x16.png"
cp assets/PNG/omnimsg-32x32.png   "$iconset/icon_16x16@2x.png"
cp assets/PNG/omnimsg-32x32.png   "$iconset/icon_32x32.png"
cp assets/PNG/omnimsg-64x64.png   "$iconset/icon_32x32@2x.png"
cp assets/PNG/omnimsg-128x128.png "$iconset/icon_128x128.png"
cp assets/PNG/omnimsg-256x256.png "$iconset/icon_128x128@2x.png"
cp assets/PNG/omnimsg-256x256.png "$iconset/icon_256x256.png"
cp assets/PNG/omnimsg-512x512.png "$iconset/icon_256x256@2x.png"
cp assets/PNG/omnimsg-512x512.png "$iconset/icon_512x512.png"
sips -z 1024 1024 assets/PNG/omnimsg-512x512.png \
  --out "$iconset/icon_512x512@2x.png" >/dev/null
iconutil -c icns "$iconset" \
  -o "$app/Contents/Resources/omnimsg.icns"

codesign --force --deep --sign - "$app"
codesign --verify --deep --strict "$app"
echo "built $app (version $version)"
find "$app" -type f | sort
