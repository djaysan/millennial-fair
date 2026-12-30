<p align="center"><img src="images/cover.png" alt="Millennial Fair 16-Bit: a gold pocket watch and a katana in front of a blue vortex" width="256"></p>

# Millennial Fair 16-Bit

**The 1995 SNES original, running natively on Switch, in widescreen.**

This is a native Nintendo Switch port of *Chrono Trigger*. It is built on [Jeffrey Wilbur's complete decompilation](https://github.com/jeff-strutb/chronotrigger), which rebuilds the original cartridge byte for byte, and on the same author's native engine, [nativeshvc](https://github.com/jeff-strutb/nativeshvc). There is no emulator in it.

No game data is included. You need your own copies of the American and the Japanese cartridge.

> **Beta.** So far it has been tested on one Switch, in handheld mode. Docked mode is built in but has not been tested. Please [report](https://github.com/djaysan/millennial-fair/issues) what you find.

## What you get

- The whole SNES game as native code, with its own art and music taken from your ROMs.
- 16:9 widescreen: you see more of the world, nothing is stretched.
- 60 fps in handheld mode. Opening or closing the era map can drop a few frames.
- English and Japanese, which you can switch while you play.
- A quick save anywhere, beside the normal saves.
- Touch works in the menus. Playing is with the buttons, so nothing covers the picture.
- More than 180 bugs of the original fixed, [each one documented](https://github.com/jeff-strutb/chronotrigger/blob/main/docs/ct/native/ORIGINAL_BUGS.md).
- Updates on the console: when there is a new version, the game asks at its next start.

With your own copies of two later versions you can also add the PlayStation movies and a restored English script (see [Movies and restored script](#movies-and-restored-script)).

Not in the Switch version yet: the CRT filter and the sharper movie settings.

## Install

You need a Switch that runs homebrew, and two ROMs you made from your own cartridges.

1. Download `millennial-fair-<version>.nro` from the [latest release](https://github.com/djaysan/millennial-fair/releases/latest), rename it to `millennial-fair.nro` and copy it to `/switch/millennial-fair/` on the SD card.
2. Put both ROMs in the same folder, or anywhere in `/roms`. Their names do not matter:

   | ROM (.sfc or .smc, unzipped) | MD5 |
   |---|---|
   | Chrono Trigger (USA) | `a2bc447961e52fd2227baed164f729dc` |
   | Chrono Trigger (Japan) | `9d56fb54af198d43dcd62550767999df` |

3. Open the Homebrew Menu with full memory (hold **R** while you start any installed game) and start Millennial Fair 16-Bit.

The first start makes the game's data from your ROMs. That takes about a minute and happens once. After that the ROMs can leave the card.

![The setup page while it makes the game's data, and the page that offers an update](images/update.png)

## Movies and restored script

Both are optional, and you can add them at any time. Copy one file or both to `/switch/millennial-fair/` and start the game: it offers to add them. This takes up to a few minutes, once, and the files can leave the card after that. **Add Files** in the port menu says which ones the game still lacks.

| Your copy | Adds | MD5 |
|---|---|---|
| Final Fantasy Chronicles (USA, Rev 1), the Chrono Trigger disc, `.bin` | the opening, seven scenes and the endings as animated movies, 290 MB on the card | `ea9a248a933657f72641eccb5b372413` |
| Chrono Trigger (USA) (En,Fr) for the DS, `.nds` | a new English script, closer to the Japanese one | `cb379392a800e236f80b55c84f123e99` |

**A** skips a movie. **Language** in the port menu changes between Restored, English and Japanese while you play.

## Controls

| Button | |
|---|---|
| A | confirm, talk |
| B | cancel, hold to run |
| X | menu |
| Y | change the party |
| L, R | previous, next |
| ZL | map of the era |
| Minus or Plus | port menu: quick save, language, buttons |
| Both sticks pressed | show or hide the frame rate |

## Saves and updates

Everything is in `/switch/millennial-fair/`: your saves in `save`, the game's data in `data`, and `log.txt`, which helps when you report a problem.

About ten seconds into a game, it asks GitHub once whether there is a newer version. Nothing is downloaded until you press Update, what arrives is checked, and the version before it stays on the card as `millennial-fair.nro.old`. To turn the check off, put a text file named `update-address.txt` with the word `off` in that folder.

A quick save made in a fight or a scene only opens in the version that made it. Make a normal save before you update.

## Build it yourself

You need Docker, Git and Python 3.

```sh
./get-sources.sh              # the decompilation and the engine, at the versions this port uses
bash port/build-switch.sh     # makes port/build/switch/millennial-fair.nro
```

No ROM is needed to build it. The restored script is only in a build made on a Mac with the two ROMs and the DS one in `chronotrigger/references`, under the names that `chronotrigger/release/data.sh` gives. The port itself is in `port/`: the renderer on OpenGL (`rr_gl.c`), the console's side (`host_switch.c`), the first start (`setup_switch.c`), the updater (`update_switch.c`) and the pages (`pages_switch.c`).

## Credits and licence

- [Jeffrey Wilbur](https://github.com/jeff-strutb): the decompilation, the native game and the engine. Without that work there would be no port.
- [djaysan](https://github.com/djaysan): the Switch port and the cover.
- [devkitPro](https://devkitpro.org) and the Mesa and libnx developers: the tools and the graphics driver.

The port is under the [GNU AGPL 3.0](LICENSE), like the engine. See [NOTICE](NOTICE) for the rest.

*Chrono Trigger* and its characters, code, art and music belong to Square Enix and their other rights holders. This is an unofficial fan project, not made, supported or endorsed by them or by Nintendo. Please do not ask for ROMs or share them here.

More 3DS, DS and handheld projects and guides on [RetroModLab](https://www.retromodlab.com).

If this saved you time, you can support my work:

[<img src="https://storage.ko-fi.com/cdn/kofi2.png?v=6" alt="Buy Me a Coffee at ko-fi.com" height="36">](https://ko-fi.com/H2H81I6YY1)
