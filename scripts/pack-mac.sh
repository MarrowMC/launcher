#!/bin/bash
# Builds the launcher as players on macOS (Apple Silicon) get it: Marrow.app inside the output
# folder, plus three files beside it:
#   <to>.dmg      disk image with Marrow.app and an Applications symlink
#   <to>.app.zip  rooted at Marrow.app/ for direct download and install
#   <to>.zip      rooted at Contents/ for in-place self-update
set -euo pipefail
caller=$PWD
cd "$(dirname "$0")/.."
root=$(pwd -P)
if [ -n "${1:-}" ]; then
    case $1 in /*) to=$1 ;; *) to=$caller/$1 ;; esac
else
    to=$root/out/marrow-macos
fi
while [ "${#to}" -gt 1 ] && [ "${to%/}" != "$to" ]; do to=${to%/}; done
to_abs=$(python3 -I -c 'import os, sys; print(os.path.realpath(sys.argv[1]))' "$to")
home_abs=$(if [ -n "${HOME:-}" ]; then python3 -I -c 'import os, sys; print(os.path.realpath(sys.argv[1]))' "$HOME"; else printf '/'; fi)
case $to_abs in
    /|"$root"|"$root/out"|"$home_abs") echo "Refusing to replace $to_abs." >&2; exit 1 ;;
esac
case $root/ in
    "$to_abs"/*) echo "Refusing to replace $to_abs." >&2; exit 1 ;;
esac

version=$(sed -n 's/^pub const VERSION: str = "\(.*\)"$/\1/p' launcher/build.blood)
build=$(sed -n 's/^pub const BUILD: u64 = \([0-9][0-9]*\)$/\1/p' launcher/build.blood)
version_re='^(0|[1-9][0-9]*)\.(0|[1-9][0-9]*)\.(0|[1-9][0-9]*)(-nightly\.(0|[1-9][0-9]*)(\.(0|[1-9][0-9]*))*)?$'
[ "${#version}" -le 64 ] && [[ $version =~ $version_re ]] || { echo "Invalid VERSION in launcher/build.blood." >&2; exit 1; }
build_re='^[0-9]+$'
[[ $build =~ $build_re ]] || { echo "Invalid BUILD in launcher/build.blood." >&2; exit 1; }
python3 -I -c 'import sys; sys.exit(0 if int(sys.argv[1]) <= 9007199254740991 else 1)' "$build" || { echo "BUILD exceeds 9007199254740991." >&2; exit 1; }

mkdir -p "$root/out"
bin="$root/out/marrow-mac-bin"
blood build launcher.main --release -o "$bin"

icon_tmp=$(mktemp -d "${TMPDIR:-/tmp}/marrow-icon.XXXXXX")
trap 'rm -rf "$icon_tmp" "$bin"' EXIT

iconset="$icon_tmp/Marrow.iconset"
mkdir -p "$iconset"
src_icon="$root/assets/brand/marrow-512.png"
for spec in \
    "16 icon_16x16.png" \
    "32 icon_16x16@2x.png" \
    "32 icon_32x32.png" \
    "64 icon_32x32@2x.png" \
    "128 icon_128x128.png" \
    "256 icon_128x128@2x.png" \
    "256 icon_256x256.png" \
    "512 icon_256x256@2x.png" \
    "512 icon_512x512.png"; do
    px=${spec%% *}
    name=${spec#* }
    sips -z "$px" "$px" "$src_icon" --out "$iconset/$name" >/dev/null
done
iconutil -c icns "$iconset" -o "$icon_tmp/Marrow.icns"

rm -rf -- "$to"
app="$to/Marrow.app"
mkdir -p -- "$app/Contents/MacOS" "$app/Contents/Resources"
install -m 755 "$bin" "$app/Contents/MacOS/Marrow"
rm -f "$bin"
cp -R launcher/art launcher/fonts "$app/Contents/Resources/"
install -m 644 launcher/catalogue.json LICENSE THIRD_PARTY_NOTICES.md "$icon_tmp/Marrow.icns" "$app/Contents/Resources/"

cat > "$app/Contents/Info.plist" <<EOF
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
    <key>CFBundleDevelopmentRegion</key>
    <string>en</string>
    <key>CFBundleDisplayName</key>
    <string>Marrow Launcher</string>
    <key>CFBundleExecutable</key>
    <string>Marrow</string>
    <key>CFBundleIconFile</key>
    <string>Marrow</string>
    <key>CFBundleIdentifier</key>
    <string>com.marrowmc.launcher</string>
    <key>CFBundleInfoDictionaryVersion</key>
    <string>6.0</string>
    <key>CFBundleName</key>
    <string>Marrow</string>
    <key>CFBundlePackageType</key>
    <string>APPL</string>
    <key>CFBundleShortVersionString</key>
    <string>${version}</string>
    <key>CFBundleVersion</key>
    <string>${build}</string>
    <key>LSMinimumSystemVersion</key>
    <string>15.0</string>
    <key>NSHighResolutionCapable</key>
    <true/>
    <key>CFBundleURLTypes</key>
    <array>
        <dict>
            <key>CFBundleURLName</key>
            <string>com.marrowmc.launcher</string>
            <key>CFBundleURLSchemes</key>
            <array>
                <string>marrow</string>
            </array>
        </dict>
    </array>
</dict>
</plist>
EOF

plutil -lint "$app/Contents/Info.plist"

# Ensure the binary links only macOS system frameworks and libraries.
libs=$(otool -L "$app/Contents/MacOS/Marrow" | tail -n +2 | awk '{print $1}')
[ -n "$libs" ] || { echo "otool -L returned no libraries for Marrow." >&2; exit 1; }
bad_libs=$(printf '%s\n' "$libs" | grep -vE '^(/System/Library/|/usr/lib/)' || true)
if [ -n "$bad_libs" ]; then
    echo "Unexpected non-system libraries in Marrow:" >&2
    printf '%s\n' "$bad_libs" >&2
    exit 1
fi

# Ad-hoc sign until a Developer ID Application certificate is configured.
codesign --force --deep -s - "$app"
codesign --verify --deep --strict "$app"

rm -f -- "$to.app.zip" "$to.zip" "$to.dmg"
ditto -c -k --norsrc --noextattr --noqtn --keepParent "$app" "$to.app.zip"
(cd "$app" && zip -q -r -9 -X "$to.zip" Contents)

dmg_stage="$icon_tmp/dmg"
mkdir -p "$dmg_stage"
ditto --norsrc --noextattr --noqtn "$app" "$dmg_stage/Marrow.app"
ln -s /Applications "$dmg_stage/Applications"
hdiutil create -volname "Marrow Launcher" -srcfolder "$dmg_stage" -ov -format UDZO -imagekey zlib-level=9 "$to.dmg" >/dev/null

echo "$(du -sh -- "$app" | cut -f1) in $(find "$app" -type f | wc -l | tr -d ' ') files at $app"
echo "archives: $to.dmg, $to.app.zip and $to.zip"
