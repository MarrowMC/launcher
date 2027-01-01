# Design

What has been decided for the launcher. A change to one of these is a decision, not a cleanup.

This is the one source for how the launcher looks and reads. Marrow's design bible is for the site and for what is
drawn in the game. Colours and measures are in `launcher/tokens.blood`, and where the two differ, the code counts.

## What it is

- It runs Marrow and nothing else. Making a pack never asks for a loader.
- Mods, packs and Marrow's own releases come from the Marrow registry.
- It does not build mods from the registry. It takes the build the registry has for this kind of computer, and
  leaves the source where it is.
- A mod nobody has built yet is left out when you play, and says so. If the pack was played with that mod before,
  Play stops and asks, because a world may have something of it to lose.

## Mods made on this computer

- They have a tab of their own in Browse, Local, which is there as soon as one was found or a folder was added.
- A saved change is built and loaded into the running game by itself. A change that needs a restart says so.
- A build that fails says why, and the last one that worked stays loaded.
- The tools that build them are for people who make mods. The launcher does not ship them.
- A local mod never leaves the computer with a shared pack.
- The launcher finds local mods by itself. A tool that makes mods nobody plays, such as probes or copies for a test, puts an empty file named `.marrow-hide` in the folder it makes them in. The launcher then leaves out that folder and all in it, unless the player adds the folder by hand.

## The look

- Big plain words in the dark on the left, one printed picture on the right, one main key, one quiet key.
- Geist for everything the launcher says. Geist Mono is for what is typed, copied or looked up letter by letter: a
  sign-in code, a folder, what the compiler says. It is never decoration, and there is no pixel face.
- The page reaches to the top of the window. On Windows and Linux the launcher draws the three keys there. On macOS the
  system's own three buttons stay, over the page. A Linux desktop that insists on its own title keeps it.
- The ground is a warm black, `#0e0d0e`, and the main key is bone, `#ece2cd`. Every colour has a name in
  `launcher/tokens.blood`, and a view paints no other.
- There is one crimson, `#b81d34`, and `#cf253e` under the pointer. It is for Play and for what is live. What is chosen
  is marked in bone. Thin crimson marks on the dark are `#ea4a60`, or nobody would see them.
- `#f2cf76` asks for a careful look, `#f17471` says that something went wrong, and `#6bd586` that all is well. Words say
  the same, so colour is never the only sign.
- Every word reads at 4.5 to 1 or better on what is behind it, and every mark that tells something at 3 to 1. `launcher/look_tests.blood`
  measures that. What is off gets a quieter ink. Only its picture fades.
- One corner, 4 points, for keys, fields, rows, pictures and what floats. What lies inside another has corners that
  follow it.
- The side has places with names: Play, Packs, Browse, then Settings and Account at the foot.
- Browse has everything there is to add: Mods, Packs, Shaders and Local. A player's own shader packs stand with the other shaders. A row's key speaks only of the pack that things go to.
- Mods and packs are lists: an icon, a name, who made it, a line about it, and filters beside the list.
- A pack's world is printed in bone at rest. Full colour is for when the game is running.
- Keys are raised, with a darker lower edge. Fields are the same idea turned over, cut into the page.
- A choice opens over the page. Nothing on a page moves because something was pressed.
- What a row can do besides opening shows in the place of its size or version, under the pointer or the keyboard. No room
  is kept empty for it.
- Notices stand at the foot, two at most, each with its own keys. One that can be undone or waits for an answer is never
  wiped by the next.
- A page with more than shows has a thin bar at its edge.
- A larger window shows more. Things grow only on a screen so large that they would be lost on it.

## Sharing

- A shared pack holds what is on. The picture and the link name the same mods and shaders. The picture
  also keeps their versions, and the link brings the newest. The page says so.
- A player's own screenshot leaves only in a picture they save themselves, never in a link.
- Links from Marrow's site open here from the first start, unless another launcher has them. Settings turns that off, and
  nothing is added before the player says so.
- What a player turned off is not sent. When a shared pack comes back, those mods stay, turned off.
- External data packs travel in a shared pack picture or code as hash-pinned references to
  `cdn.modrinth.com` (exact size plus SHA-512 and/or BLAKE3), never as bundled `.zip` files. When
  a download fails, the launcher links to the official Modrinth page and accepts a matching local
  `.zip`.

## Releases

- The launcher has its own releases, in two channels: stable and nightly.
