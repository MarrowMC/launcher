# Source before building on Linux: . scripts/env.sh
# With `release` after it, what is built can be moved to another computer.
#
# Needs Clang 19 or newer with lld, and the development packages of curl, Wayland, XCB, xkbcommon,
# FreeType, HarfBuzz and Fontconfig.
#
# The renderer, wgpu-native, is in no distribution. It is fetched once, at one version, and checked.
# Blood reads C headers for other packages only from the system's folders and from the compiler's
# own, so out/linux is laid out as a compiler: `bin/cc` hands on to Clang, beside its `include`.
if [ -z "${BASH_VERSION:-}" ]; then
    echo "Source scripts/env.sh from bash." >&2
    return 1
fi

marrow_sq() {
    printf "'%s'" "${1//\'/\'\\\'\'}"
}

marrow_env() {
    local root here arch sha url clang="" cand found ver major cc=cc rpath
    root=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd) || return 1
    here=$root/out/linux
    mkdir -p "$here/bin" "$root/out/lib" || return 1

    case $(uname -m) in
        x86_64) arch=x86_64 sha=95a4d90c071005a98d03eab348beaa6b07e16eb00d1dcdb9f8348f75eb97ec5a ;;
        aarch64) arch=aarch64 sha=015fcdf1dbae82e614a783cc38017e5399ae0927a889fe9b69c9b664bc61b47a ;;
        *) echo "Marrow is not built for $(uname -m)." >&2; return 1 ;;
    esac
    if [ ! -f "$root/out/lib/libwgpu_native.so" ] || [ ! -f "$here/include/webgpu/webgpu.h" ]; then
        url=https://github.com/gfx-rs/wgpu-native/releases/download/v29.0.1.1/wgpu-linux-$arch-release.zip
        curl --proto '=https' --proto-redir '=https' --tlsv1.2 -fsSL --retry 3 -o "$here/wgpu.zip" "$url" || { rm -f "$here/wgpu.zip"; return 1; }
        (cd "$here" && printf '%s  wgpu.zip\n' "$sha" | sha256sum -c --quiet) || { rm -f "$here/wgpu.zip"; return 1; }
        rm -rf "$here/wgpu" "$here/include"
        python3 -I -m zipfile -e "$here/wgpu.zip" "$here/wgpu" || return 1
        mv "$here/wgpu/include" "$here/include" && mv "$here/wgpu/lib/libwgpu_native.so" "$root/out/lib/" || return 1
        rm -rf "$here/wgpu" "$here/wgpu.zip"
    fi

    for cand in clang-23 clang-22 clang-21 clang-20 clang-19 clang; do
        found=$(command -v "$cand") || continue
        ver=$("$found" -dumpversion 2>/dev/null) || continue
        major=${ver%%.*}
        case $major in
            ''|*[!0-9]*) continue ;;
        esac
        if [ "$major" -ge 19 ]; then clang=$found; break; fi
    done
    [ -n "$clang" ] || { echo "Clang 19 or newer is required." >&2; return 1; }
    # `ui` names its libraries in inline assembly, which Blood refuses from other packages
    # (anomalyco/blood#229). Without __ELF__ it leaves them out, and launcher/package.blood names them.
    # A finished folder has the renderer in lib, beside the program. Tests run far from it.
    rpath="-Wl,-rpath,\$ORIGIN/lib"
    if [ "$1" = release ]; then cc=cc-release; else rpath="$rpath:$root/out/lib"; fi
    {
        printf '#!/bin/sh\n'
        printf 'exec %s -DUI_LINUX_HAS_WGPU=1 -U__ELF__ %s %s %s -Wno-unused-command-line-argument "$@"\n' \
            "$(marrow_sq "$clang")" \
            "$(marrow_sq "-I$here/include")" \
            "$(marrow_sq "-L$root/out/lib")" \
            "$(marrow_sq "$rpath")"
    } > "$here/cc.new" || return 1
    # Blood builds everything again for a new compiler, so an unchanged one is left alone.
    if cmp -s "$here/cc.new" "$here/bin/$cc"; then rm -f "$here/cc.new"
    else chmod +x "$here/cc.new" && mv "$here/cc.new" "$here/bin/$cc" || return 1; fi
    export BLOOD_CC="$here/bin/$cc"
}

if marrow_env "${1:-}"; then
    unset -f marrow_env marrow_sq
else
    unset -f marrow_env marrow_sq
    return 1
fi
