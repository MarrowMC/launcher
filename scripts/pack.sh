#!/bin/bash
# Builds the launcher as players on Linux get it: out/marrow-linux, with the program, the renderer in
# lib, its fonts, pictures and what the registry held on the day, and what a menu needs to show it.
# It runs from wherever the folder is put. `add-to-menu.sh` inside puts it in the player's menu.
set -euo pipefail
cd "$(dirname "$0")/.."
to=${1:-out/marrow-linux}
. scripts/env.sh release
blood build launcher.main --release -o out/marrow-release
rm -rf "$to"
mkdir -p "$to/lib"
install -m 755 out/marrow-release "$to/marrow"
rm out/marrow-release
install -m 644 out/lib/libwgpu_native.so "$to/lib/"
cp -r launcher/art launcher/fonts launcher/catalogue.json "$to/"
# What is in the folder from others goes out with the terms it came under.
install -m 644 LICENSE THIRD_PARTY_NOTICES.md "$to/"
install -m 644 licences/wgpu-native.txt "$to/lib/libwgpu_native.LICENSE.txt"

# The largest picture in the icon Windows uses, which is a PNG.
python3 -I - launcher/art/marrow.ico "$to/marrow.png" <<'EOF'
import struct, sys
b = open(sys.argv[1], "rb").read()
size, at = max(struct.unpack_from("<II", b, 14 + 16 * i) for i in range(struct.unpack_from("<H", b, 4)[0]))
assert b[at:at + 4] == b"\x89PNG"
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
set -e
here=$(cd "$(dirname "$0")" && pwd)
apps=${XDG_DATA_HOME:-$HOME/.local/share}/applications
mkdir -p "$apps"
exe=$(printf %s "$here/marrow" | sed 's/\\/\\\\\\\\/g; s/["`$]/\\\\&/g; s/%/%%/g')
icon=$(printf %s "$here/marrow.png" | sed 's/\\/\\\\/g')
grep -vE '^(Exec|Icon)=' "$here/marrow.desktop" > "$apps/marrow.desktop"
printf 'Exec="%s"\nIcon=%s\n' "$exe" "$icon" >> "$apps/marrow.desktop"
echo "Marrow is in your menu."
EOF
chmod 755 "$to/add-to-menu.sh"
echo "$(du -sh "$to" | cut -f1) in $(find "$to" -type f | wc -l) files at $to"
