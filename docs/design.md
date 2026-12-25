# Design

What has been decided for the launcher. A change to one of these is a decision, not a cleanup.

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
- Geist only. No pixel face, and no monospace as decoration.
- The side has places with names: Play, Packs, Browse, then Settings and Account at the foot.
- Browse has everything there is to add: Mods, Packs, Shaders and Local. A player's own shader packs stand with the other shaders. A row's key speaks only of the pack that things go to.
- Mods and modpacks are lists: an icon, a name, who made it, a line about it, and filters beside the list.
- A pack's world is printed in bone at rest. Full colour is for when the game is running.
- Keys are raised, with a darker lower edge. Fields are the same idea turned over, cut into the page.
- A choice opens over the page. Nothing on a page moves because something was pressed.

## Sharing

- A shared pack holds what is on. The picture and the link always agree.
- A player's own screenshot leaves only in a picture they save themselves, never in a code or a link.
- What a player turned off is not sent. When a shared pack comes back, those mods stay, turned off.

## Releases

- The launcher has its own releases, in two channels: stable and nightly.
