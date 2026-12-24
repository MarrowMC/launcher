#!/bin/bash
# Builds the launcher as players on Linux get it: out/marrow-linux, with the program, the renderer in
# lib, its fonts, pictures and what the registry held on the day, and what a menu needs to show it.
# It runs from wherever the folder is put. `add-to-menu.sh` inside puts it in the player's menu.
set -euo pipefail
caller=$PWD
cd "$(dirname "$0")/.."
root=$(pwd -P)
if [ -n "${1:-}" ]; then
    case $1 in /*) to=$1 ;; *) to=$caller/$1 ;; esac
else
    to=$root/out/marrow-linux
fi
to_abs=$(python3 -I -c 'import os, sys; print(os.path.realpath(sys.argv[1]))' "$to")
home_abs=$(if [ -n "${HOME:-}" ]; then python3 -I -c 'import os, sys; print(os.path.realpath(sys.argv[1]))' "$HOME"; else printf '/'; fi)
case $to_abs in
    /|"$root"|"$root/out"|"$home_abs") echo "Refusing to replace $to_abs." >&2; exit 1 ;;
esac
case $root/ in
    "$to_abs"/*) echo "Refusing to replace $to_abs." >&2; exit 1 ;;
esac
. scripts/env.sh release
blood build launcher.main --release -o out/marrow-release
rm -rf -- "$to"
mkdir -p -- "$to/lib"
install -m 755 out/marrow-release "$to/marrow"
rm -f out/marrow-release
install -m 644 out/lib/libwgpu_native.so "$to/lib/"
cp -r launcher/art launcher/fonts launcher/catalogue.json "$to/"
# What is in the folder from others goes out with the terms it came under.
install -m 644 LICENSE THIRD_PARTY_NOTICES.md "$to/"
install -m 644 licences/wgpu-native.txt "$to/lib/libwgpu_native.LICENSE.txt"
install -m 644 licences/wgpu-native-crates.txt "$to/lib/libwgpu_native.THIRD_PARTY.txt"

# The largest picture in the icon Windows uses, which is a PNG.
python3 -I - launcher/art/marrow.ico "$to/marrow.png" <<'EOF'
import struct, sys
b = open(sys.argv[1], "rb").read()
size, at = max(struct.unpack_from("<II", b, 14 + 16 * i) for i in range(struct.unpack_from("<H", b, 4)[0]))
assert at + size <= len(b) and b[at:at + 4] == b"\x89PNG"
open(sys.argv[2], "wb").write(b[at:at + size])
EOF

# For a package that installs `marrow` and its icon where the system looks for them.
cat > "$to/marrow.desktop" <<'EOF'
[Desktop Entry]
Type=Application
Name=Marrow
Comment=Play Minecraft with mods
Exec=marrow
Icon=marrow
Categories=Game;
StartupWMClass=marrow
EOF
cat > "$to/add-to-menu.sh" <<'EOF'
#!/bin/sh
# Puts Marrow in this player's menu, from the folder it is in now. Run it again after moving it.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
nl='
'
cr=$(printf '\r')
case $here in
    *"$nl"*|*"$cr"*) echo "Move Marrow to a folder whose path has no line break." >&2; exit 1 ;;
esac
case ${XDG_DATA_HOME:-} in
    /*) data=$XDG_DATA_HOME ;;
    *)
        [ -n "${HOME:-}" ] || { echo "HOME is not set." >&2; exit 1; }
        data=$HOME/.local/share
        ;;
esac
apps=$data/applications
mkdir -p "$apps"
exe=$(printf '%s\n' "$here/marrow" | sed 's/\\/\\\\\\\\/g; s/["`$]/\\\\&/g; s/%/%%/g')
icon=$(printf '%s\n' "$here/marrow.png" | sed 's/\\/\\\\/g')
tmp=$(mktemp "$apps/.marrow.desktop.XXXXXX")
trap 'rm -f "$tmp"' EXIT
grep -vE '^(Exec|Icon)=' "$here/marrow.desktop" > "$tmp"
printf 'Exec="%s"\nIcon=%s\n' "$exe" "$icon" >> "$tmp"
chmod 644 "$tmp"
mv -f "$tmp" "$apps/marrow.desktop"
trap - EXIT
echo "Marrow is in your menu."
EOF
chmod 755 "$to/add-to-menu.sh"
echo "$(du -sh -- "$to" | cut -f1) in $(find "$to" -type f | wc -l) files at $to"
