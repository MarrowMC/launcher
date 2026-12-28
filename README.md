# Marrow Launcher

The desktop launcher for [Marrow](https://github.com/MarrowMC/marrow), a standalone Minecraft mod loader.
It keeps packs, gets Minecraft and Marrow, signs you in and starts the game.

## Status

In development. The first version, `0.0.1`, is being prepared. `CHANGELOG.md` says what is in it, and what is not.

- **Game:** unmodified Minecraft Java Edition `26.4.1` on JDK 25. The launcher gets both.
- **Systems:** Windows x86_64 is the one it is built and tested on. On Linux x86_64 it builds, passes its tests and
  has played a world, but only in a container without a real graphics card or desktop.
  On macOS (Apple Silicon) it builds, passes its tests and opens, but playing there has not been tried. There is no
  build for Linux on arm64. On Windows and Linux the processor needs AVX2.
- **Mods:** a mod from the registry can be played once the registry has a build of it for your kind of computer.
  Not every mod has one yet. The launcher builds only the mods you are making yourself.
- **Sign-in:** uses Marrow's own Microsoft client ID, stamped from `MARROW_MSA_CLIENT_ID` at release time
  (set `MARROW_CLIENT` in development builds).
- **Updating itself:** signed releases check for Ed25519-verified updates when stamped with a build number and channel, with an origin and public key set. Development builds never check, and `MARROW_DISABLE_UPDATES=1` turns checks off.

## Signing in

You sign in with Microsoft, in your browser (PKCE) or with a code to type on their page. Minecraft then says
whether you own the game, and nobody plays without that. Tokens stay in the system's keychain: Credential Manager
on Windows, Keychain on macOS, the Secret Service on Linux. There is no file to fall back to.

After every update, and after every build of your own, macOS asks for your login password once before Marrow can read
that sign-in. Press "Always Allow". This stays so until Marrow is signed with an Apple Developer ID.

## Making mods

The launcher finds the mods you are working on and lists them in Browse, under Local. Put one in a pack, and Play builds it.
Nothing has to be published to the registry first, and nobody has to merge anything: the build is made from your folder,
on your computer, and kept in the launcher's own `made` folder.
A pack keeps the Marrow it was first played with. When the `sdk` in your mod's `marrow.blood` asks for a newer one,
Play says which Marrow it needs before building, and one press moves the pack to it. While the game runs, saving a file builds it again and swaps the code in. New blocks, items and pictures need a
restart, and the launcher says so.

It looks in your home folder, under `dev`, `code`, `projects`, `src`, `repos`, `source/repos`, `git`, `workspace`,
`Developer` and, except on macOS, `Documents`. On Windows that includes `Documents` in OneDrive, but nothing that is only
in the cloud is opened. For a mod anywhere else, press Add folder in Browse. On Linux that needs `zenity` or
`kdialog`.

You need [Blood](https://github.com/anomalyco/blood) and clang (LLVM 16 or newer) on your own computer. The launcher
gets Marrow's own tools, and never installs the other two. Playing mods from the registry needs none of this.

By default the launcher shares its data folder with the standalone `marrow` CLI (`%LOCALAPPDATA%\marrow` on Windows,
`$XDG_DATA_HOME/marrow` or `~/.local/share/marrow` on Linux and macOS). Moving that folder in Settings also moves
shared folders such as `sdk/`, `runtimes/` and `cache/` and records the new path in `storage.json`. The standalone
`marrow` CLI does not read `storage.json`, so set `MARROW_HOME` to the new folder if you use it too.

## Playing with friends

Experimental (off by default): turn on **Play with friends (experimental)** in Settings to enable it. The transport encryption in [ligament](https://github.com/MarrowMC/ligament) has not been audited yet and has not been tested across two separate homes or on macOS/arm64.

Two launchers find each other through a relay, a small program from [ligament](https://github.com/MarrowMC/ligament).
`relay.marrowmc.com:443/udp` is not answering yet. Until it is, run a relay and name it to both launchers:

```bash
blood build relay.main --release --opt s -o out/relay    # in a checkout of ligament
./out/relay --port 4433                                  # UDP, on every IPv4 address of this computer
```

```powershell
Marrow.exe --relay 192.0.2.1:4433                        # the same address on both computers
```

- Use an address that both computers can reach, also on the one the relay runs on. With `127.0.0.1` the launcher talks to
  nobody but this computer.
- The firewall of the relay's computer has to let that UDP port in.
- On macOS 15 or newer, start the launcher from Terminal. Anything else has to be allowed onto the local network first.
- Close a launcher that is already open. The flag counts from the start, so a second one only brings the first to the front.
- The launcher says at the bottom of its window which relay it was given.

## Layout

| Folder | What it is |
| --- | --- |
| `launcher/` | The app: its window, its state, and the workers behind it |
| `installer/` | The per-user Windows installer and uninstaller |
| `packages/net` | HTTPS and downloads, through each system's own library |
| `packages/store` | Mods from the registry: planning, fetching, checking and locking them |
| `packages/account` | Microsoft sign-in, and secrets kept by the system |
| `packages/game` | Getting Minecraft, Java and Marrow, and starting the game |
| `packages/renew` | How the launcher replaces itself with a newer, signed one |
| `packages/smith` | Finding, building and reloading the mods you are making |
| `packages/art` | Bakes the pictures the launcher ships with |
| `assets/brand` | The logo sources |
| `scripts` | Building, packing and capturing the launcher |
| `docs/design.md` | What has been decided, and why |

The app may use any package. No package uses the app.

## What is not Blood

- `packages/net/native`: C, for WinHTTP and libcurl.
- `launcher/native`: C, for the launcher's own title bar on Windows and Linux, and `statvfs` free-space checks on Linux and macOS.
- `installer/native`: C and an application manifest, for the Windows installer's native task dialogs, shortcuts, registry entries and embedded resources.
- `packages/account/native`: C and Objective-C, for each system's keychain.
- `scripts/*.ps1`: PowerShell, for building, packing and capturing on Windows.
- `scripts/*.sh`: Bash, for building and packing on Linux and macOS. They use Python 3 for archives and the icon.
- `scripts/*.mjs` and `scripts/*.py`: Node, and Python with Pillow. They refresh the catalogue the launcher ships
  with, lay captures side by side, sign releases, and stand in for a release service in a test. Building needs neither.
- On Linux, [wgpu-native](https://github.com/gfx-rs/wgpu-native): the renderer, written in Rust. `scripts/env.sh`
  downloads one fixed version and checks its SHA-256.

## Build

You need Blood `0.0.29`. On Windows you also need Visual Studio Build Tools with the C++ workload.

```powershell
. .\scripts\env.ps1                # Windows only: finds the C tools
blood pkg fetch                    # once, after getting the source
blood check --all-errors
blood test launcher                # or packages/net, packages/store and so on
blood build launcher.main --release -o out\marrow.exe
.\scripts\pack.ps1                 # out\Marrow, as players get it
```

On Linux you need Clang 19 or newer with lld, Python 3, and the development packages of curl, Wayland, XCB, xkbcommon,
FreeType, HarfBuzz and Fontconfig.

```bash
. scripts/env.sh                   # finds Clang, and gets the renderer the first time
blood pkg fetch                    # once, after getting the source
blood check --all-errors
blood test launcher                # packages/account needs an unlocked keyring
bash scripts/pack.sh               # out/marrow-linux, as players get it
```

On macOS you need the Xcode command line tools. The steps are the same without `scripts/env.sh`, and
`bash scripts/pack-mac.sh` makes `out/marrow-macos/Marrow.app`.

Two tests in `launcher/bench_live_tests.blood` play the real game: one plays a mod being made and saves into it, the
other downloads a published pack. One in `launcher/meeting_live_tests.blood` has the real game open its world to a
friend. They do nothing, and still pass, unless `MARROW_BENCH_LIVE` names a folder set up as the
file describes. Other live tests say in their comments what they need.

## Release

1. Put the version in `launcher/build.blood` and write its part of `CHANGELOG.md` for players.
2. Run the `Release` workflow on `main`. For each system it checks, tests, packs, and starts what it packed. Then it makes
   a draft with the files, their checksums and the notes. It takes Marrow's client ID from `MARROW_MSA_CLIENT_ID`, a
   secret or variable of the repository. Without one, non-PR runs of the workflow fail.
3. If the draft was made without the signing key, sign it on the computer that has it, with
   `node scripts/sign-release.mjs sign-draft --tag v0.0.1 --repo MarrowMC/launcher --key <file>`. Launchers only
   take a signed version as an update.
4. Read the draft, and publish it by hand. That makes the tag.

`scripts/notices.ps1` writes the notices of the renderer for Linux again when its version changes. It needs cargo.

## Licence

MIT. Fonts and pictures from others are listed in [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

NOT AN OFFICIAL MINECRAFT PRODUCT. NOT APPROVED BY OR ASSOCIATED WITH MOJANG OR MICROSOFT.
