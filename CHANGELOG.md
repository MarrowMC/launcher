# Changelog

What changed in the Marrow Launcher, newest first.

## 2026-12-25 v0.0.1

The first version of the Marrow Launcher, to try out. It gets Minecraft `26.4.1`, Java and Marrow, keeps your packs, and starts the game.

### What it does

- **Browse** mods, modpacks and shaders, and download them in one press.
- **Packs** keep the exact versions they were played with. Every change can be undone, and an older version is one press away.
- **Permissions** are shown before you download a mod, and you are asked when an update wants more.
- **Your own mods** are found on your computer, built when you press Play, and swapped into the running game when you save.
- **Shader packs** of your own work as `.zip` files.
- **Worlds** of every pack are in one place, and you can copy in worlds from other launchers. Those are never changed.
- **Sharing** a pack takes a code, a link or a picture.

You need a Microsoft account that owns Minecraft: Java Edition.

### Install

- **Windows:** unpack the `.zip` and open `Marrow.exe`. Windows warns about it, because this version is not signed. Choose "More info", then "Run anyway".
- **Linux:** unpack the `.tar.gz` and start `marrow`. `add-to-menu.sh` puts it in your menu. You need a system about as new as Ubuntu 24.04, a Vulkan driver, and GNOME Keyring or KWallet for your sign-in.

`SHA256SUMS` has a checksum for every file.

### What to know first

- On Linux the game starts, but nobody has opened a world there yet.
- There is no version for macOS yet.
- It does not update itself. A new version has to be downloaded here.
- Not every mod in the registry is ready to play. The launcher says which are not.
- Building your own mods needs Blood and clang on your computer.
