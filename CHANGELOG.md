# Changelog

What changed in the Marrow Launcher, newest first.

## 2027-01-02 v0.0.3

Play with friends, install and store Marrow on another drive, and start fresh packs with video settings that fit your computer.

### What is new

- **Play Together (experimental, off by default):** turn it on in Settings to invite friends from a running game with a one-click invite link, approve visitors with a one-time "Let in" or "Not now" prompt, and sync registry mods and live pack updates (#196). While off, it stays hidden and makes no keychain calls, DNS lookups, or network connections.
- **External data packs:** shared packs can now carry hash-pinned data pack references from Modrinth without bundling the `.zip` files (#269). The launcher checks exact size, digest, and ZIP contents before placing them in the pack's `datapacks/` folder, keeps your own files untouched, and offers a manual "Choose .zip" and "Open download page" fallback. Use Marrow `v0.3.31` or newer to load them in worlds.
- **Video settings that fit your computer:** a new pack with no `options.txt` of its own (and none to copy from another pack or ordinary Minecraft) now starts with Minecraft `26.4.1` video settings matched to your graphics card, CPU threads, and memory (#265). Existing settings are never changed.
- **Other drives and folder moves:** choose a custom install and data folder in the Windows installer, or move your Marrow data folder from Settings on Windows and Linux (#218, #220, #237). Moves check free space, journal same-volume renames, and keep your original files safe if interrupted (#221, #222, #223, #264).
- **Mod Gallery tab:** mod pages with screenshots now have a Gallery tab with before-and-after split comparisons and inline images in descriptions (#212).
- **Faster Browse:** searches with misspelled names are faster, and browsing the catalogue does less repeated copying and row work (#215, #217).
- **Blood 0.0.30:** built with Blood `0.0.30` and updated `ligament` dependencies (#226, #227, #266, #270).

### Fixes

- **Downloads and connections:** a short drop in connection no longer ends a download (#219), Windows requests disable automatic WinHTTP authentication (#255), and IPv6 addresses are kept when joining servers (#262).
- **Play Together on macOS:** stopping an invite or signing out now waits for the local connection to become writable and keeps `/unpublish` open until answered (#268).
- **Log cleanup:** scrub leftover access tokens from crash logs on detach and before opening folders or logs (#267).
- **Shaders:** turning off a shader now clears the stale `active_pack` entry in `config/marrow.bcfg` (#241).
- **Local mods:** local pack folders with `mods/` are treated as multi-mod bundles (#240), build errors keep their file and line on newer Marrow (#213), `clang` is included in the build fingerprint (#257), and Linux checks versioned `clang` 16+ and `~/.local/bin` (#233).
- **Windows installer and folder picker:** uninstall only unregisters after the install folder is removed (#259), the Welcome dialog handles DPI changes (#258), install paths are capped at 180 characters to stay under `MAX_PATH` (#260), and trailing dots, spaces, and invalid Windows path segments are rejected (#256).
- **Storage and background tasks:** concurrent background tasks no longer race on shared files (#263), and folder moves allow resolved symlink parent folders on POSIX (#261).
- **Linux desktop:** `marrow://` link registration refreshes `mimeinfo.cache` and cleans `mimeapps.list` (#236), `libsecret` GIO and D-Bus errors are classified accurately (#235), and Wayland `xdg_toplevel` v4+ slots and X11 `_NET_SUPPORTED` / window-state checks are guarded (#234, #254).

### Install

- **Windows:** download and run `marrow-launcher-0.0.3-windows-x86_64-setup.exe`. No administrator rights are needed. Windows may warn about it because this version is not code-signed yet; choose "More info", then "Run anyway".
- **macOS:** for Apple Silicon, with macOS 15 or newer. Open `marrow-launcher-0.0.3-macos-arm64.dmg` and drag `Marrow.app` to `Applications`. macOS stops it the first time because Apple has not checked it; allow it in System Settings with "Open Anyway".
- **Linux:** unpack the `.tar.gz` and start `marrow`. `add-to-menu.sh` puts it in your menu.

The plain `.zip` files remain the archives the launcher updates itself with. `SHA256SUMS` has a checksum for every file.

## 2026-12-29 v0.0.2

Easier installs on Windows and macOS. You no longer have to unpack a `.zip` by hand to get started.

### What is new

- **Windows installer:** a single-click `-setup.exe` installs Marrow Launcher for your Windows account with no administrator prompt. It puts Marrow in `%LOCALAPPDATA%\Programs\Marrow`, adds a Start menu shortcut and an optional desktop shortcut, registers `marrow://` links, and shows up in Windows Installed apps (Apps & features) for clean uninstall.
- **Clean Windows uninstall:** uninstalling removes the launcher, its shortcuts, and its registry entries while keeping your packs, worlds, and settings untouched.
- **macOS disk image:** a `.dmg` lets you drag `Marrow.app` straight into `Applications`.

### Fixes

- **Local mod reload:** adding a new block, item, or keybind while the game runs now asks for a restart instead of staying on "Building".
- **Clearer mod errors:** mistakes Marrow finds before building a local mod now name the file and line.

### Install

- **Windows:** download and run `marrow-launcher-0.0.2-windows-x86_64-setup.exe`. No administrator rights are needed. Windows may warn about it because this version is not code-signed yet; choose "More info", then "Run anyway".
- **macOS:** for Apple Silicon, with macOS 15 or newer. Open `marrow-launcher-0.0.2-macos-arm64.dmg` and drag `Marrow.app` to `Applications`. macOS stops it the first time because Apple has not checked it; allow it in System Settings, under Privacy & Security, with "Open Anyway".
- **Linux:** unpack the `.tar.gz` and start `marrow`. `add-to-menu.sh` puts it in your menu.

The plain `.zip` files remain the archives the launcher updates itself with. `SHA256SUMS` has a checksum for every file.

## 2026-12-29 v0.0.1

The first version of the Marrow Launcher, to try out. It gets Minecraft `26.4.1`, Java and Marrow, keeps your packs, and starts the game.

### What it does

- **The first start** offers Marrow Starter, a small pack with a shader. One press plays it.
- **Browse** mods, packs and shaders, and add them to a pack in one press.
- **Packs** keep the exact versions they were played with. Every change can be undone, and an older version is one press away.
- **Permissions** are shown before you add a mod. The launcher asks before a mod may use your files, the internet, other programs or your microphone, and again when an update wants more.
- **Your own mods** are found on your computer, built when you press Play, and swapped into the running game when you save.
- **Shader packs** of your own work as `.zip` files.
- **Worlds** of every pack are in one place, and you can copy in worlds from other launchers. Those are never changed.
- **Sharing** a pack takes a link or a picture. Before you add one, you see every mod in it.
- **Links** from marrowmc.com open in the launcher. You can turn that off in Settings.
- **Updates** download in the background while the launcher is open. Press the red Update button in the top bar, or Update in Settings, to install and restart.
- **Bugs and ideas** go to a form on GitHub, from Settings or right where a start failed. Your version and system are filled in, and after a crash the end of the log. Nobody else can read it until you submit the form.

You need a Microsoft account that owns Minecraft: Java Edition.

On Windows and Linux your processor needs AVX2. Intel has it since 2013 and AMD since 2015, but some later Pentium and Celeron models do not. Without it the launcher does not open.

### Install

- **Windows:** unpack the `.zip` and open `Marrow.exe`. Windows warns about it, because this version is not signed. Choose "More info", then "Run anyway".
- **Linux:** unpack the `.tar.gz` and start `marrow`. `add-to-menu.sh` puts it in your menu. You need a system about as new as Ubuntu 24.04, a Vulkan driver, and GNOME Keyring or KWallet for your sign-in.
- **macOS:** for Apple Silicon, with macOS 15 or newer. Unpack the `.app.zip` and open Marrow. macOS stops it the first time, because Apple has not checked it. Allow it in System Settings, under Privacy & Security, with "Open Anyway".

The plain `.zip` files for Linux and macOS are what the launcher updates itself with. `SHA256SUMS` has a checksum for every file.

### What to know first

- On Linux a world has only been played in a test without a real graphics card or desktop.
- On a Mac the launcher opens, but playing with it has not been tried yet. Links from marrowmc.com do not open in it there.
- On a Mac, macOS will ask for your login password when you play for the first time after an update. Press "Always Allow".
- Updating itself has only been tried with a test service, because this is the first version there is.
- Not every mod in the registry is ready to play. The launcher says which are not.
- Building your own mods needs Blood and clang on your computer.
