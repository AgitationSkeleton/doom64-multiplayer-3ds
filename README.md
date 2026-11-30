# Doom 64 Multiplayer for Nintendo 3DS

The [Doom 64 Splitscreen](https://github.com/AgitationSkeleton/doom64-splitscreen) multiplayer mod, ported to the
**Nintendo 3DS**: deathmatch, co-op, Team Deathmatch and Capture the Flag with bots, on one console or over local
wireless with up to four, plus touch-screen menus and automap, stereoscopic 3D and widescreen.

Built on [DOOM64-RE](https://github.com/Erick194/DOOM64-RE), the complete reverse engineering of Doom 64 by [GEC].
No Doom 64 data is included: a small builder makes the game from **your own Doom 64 (USA) ROM**.

> Tested on hardware: the campaign, Bot Match, and local wireless between consoles (2DS XL and 3DS XL).
> Reports are welcome.

| | |
|---|---|
| ![Bot Match on LIMEWAR's Dwayne Go](docs/screenshots/01-botmatch.png) | ![Bot Match on LIMEWAR's Slime Time](docs/screenshots/02-botmatch.png) |
| *Bot Match on LIMEWAR's Dwayne Go: a rocket at close range, the kill message in the players' colours; the automap on the touch screen* | *Slime Time, against three bots* |
| ![Main menu](docs/screenshots/03-main-menu.png) | ![Bot Match setup](docs/screenshots/04-botmatch-menu.png) |
| *The main menu is on the touch screen* | *Bot Match setup* |

Screenshots are captures of the game itself (top screen above, touch screen below).

## Features

- **Bot Match** on one console: deathmatch, co-op, Team Deathmatch or Capture the Flag against or alongside up to three
  bots, with frag, capture and time limits, DM flags and mutators (Item Randomizer, Full Randomizer, Instagib,
  Rocket Arena, Super Shotguns, Slappers Only). Everything the [N64 mod](https://github.com/AgitationSkeleton/doom64-splitscreen)
  has, one player per screen.
- **Local wireless** for 2 to 4 consoles (one player each, bots fill the rest), hosted and joined from the main menu.
  A link indicator in the corner of the touch screen shows the connection, as in PsyDoom 3DS. Every console runs the
  same game in lockstep: only controller input crosses the link. Each player's options (volume, brightness, display,
  controls, sensitivity, autorun) stay their own and are saved on their own console.
- **The campaign**, with saved games: save and load anywhere from the pause menu, as Doom 64 EX does, besides the
  original passwords (entered on the touch screen).
- **Touch screen:** every menu is on it (tap or use the buttons), and in play it shows the automap, which you can drag
  around. While paused in multiplayer, the top screen shows the scores.
- **Stereoscopic 3D** with the 3D slider: the world sits behind the screen at a natural eye spacing, with the sky at
  infinity and the weapon and HUD at the screen. Slider down: plain 2D at no cost.
- **Widescreen** (Options > Display), and up to 60 frames per second on a New 3DS (30 on an Old 3DS).
- **LIMEWAR**: eleven deathmatch levels by Vio, converted from Doom 2 to Doom 64 (the "Limewar" episode). Included and
  on by default; the title screen plays live bot matches on them.
- **Brutal Doom 64 deathmatch maps** (optional): the builder converts the nine deathmatch maps of
  [Brutal Doom 64](https://www.moddb.com/mods/brutal-doom-64) from your own copy. They are not included.
- **Controls** are PsyDoom 3DS's three schemes (Modern, PSX, PSX Alt), chosen in Options > Controls, with autorun.
  See [docs/CONTROLS.md](docs/CONTROLS.md).
- Your **3DS profile name** is your player name in multiplayer (scores, Capture the Flag messages, intermissions).
- Options > Display also has **Blood: Red/Green**, as Doom 64 EX offers, and a frame counter.

## Setting it up

You need:

- your own **Doom 64 (USA)** ROM, the original release (revision 1.0), in any byte order (`.z64`, `.v64`, `.n64`);
- a 3DS with custom firmware ([Luma3DS](https://3ds.hacks.guide/)) to install the `.cia`, or the Homebrew Launcher
  for the `.3dsx`;
- for sound, the console's DSP firmware dumped once to `sdmc:/3ds/dspfirm.cdc` (the DSP1 homebrew does it); without
  it the game runs silent;
- on Windows, nothing else if you use the builder `.exe`; otherwise Python 3.8 or newer.

Steps:

1. Download the builder from the [Releases page](../../releases): `doom64-3ds-builder-X.Y.Z.exe` (Windows) or
   `doom64-3ds-builder-X.Y.Z.zip` (any system with Python).
2. Run it (the `.exe`, or `Doom 64 3DS Builder.pyw` / `python tools/builder/builder_gui.py`).
3. Pick your Doom 64 ROM. The builder checks it straight away (MD5) and tells you if it is the wrong release or a bad
   dump.
4. Leave *LIMEWAR deathmatch levels* on (hover it for details), or untick it. Optional, under *Advanced*: point it at
   your unzipped Brutal Doom 64 v2.0 folder to add its deathmatch maps.
5. Choose a folder and click **Build**. In under a minute it writes `Doom64MP.cia` and `Doom64MP.3dsx` there. Your
   ROM is never changed.
6. Install `Doom64MP.cia` with FBI (it shows up as *Doom 64 Multiplayer* on the HOME Menu), or copy `Doom64MP.3dsx`
   to `sdmc:/3ds/` and start it from the Homebrew Launcher. A newer `.cia` upgrades the installed one in place.

The game keeps its saves, settings and a log in `sdmc:/3ds/doom64mp/`.

There is also a console version: `python tools/builder/build3ds.py --rom "Doom 64 (USA).z64"`.
See [tools/builder/README.md](tools/builder/README.md) for every option.

## Playing

- **Bot Match** (main menu): set the game mode, DM flags, difficulty, bots and their skill, episode and map, limits,
  then *Start Game*.
- **Local Wireless** (main menu): one console hosts, the others join; the host then sets up the match the same way.
- **New Game / Load Game**: the campaign. The pause menu (START) has Save Game.
- In play, SELECT switches the touch-screen map between lines and textures.

## Building from source

Developers only; players use the builder above.

1. Install [devkitPro](https://devkitpro.org/wiki/Getting_Started) with the `3ds-dev` package, Python 3 with Pillow,
   and for `.cia` files [makerom](https://github.com/3DSGuy/Project_CTR/releases) and
   [bannertool](https://github.com/Steveice10/bannertool/releases) (on `PATH` or in `tools\3ds\bin\`).
2. Make the data from your ROM: `python tools/make_data.py "Doom 64 (USA).z64" data` (add `--bd64 <folder>` for the
   Brutal Doom 64 maps).
3. `powershell -ExecutionPolicy Bypass -File scripts\build_3ds.ps1`. Outputs land in `dist\`; they contain your game
   data, so do not share them.

Layout:

| Path | |
|---|---|
| `game/` | the game: the Doom 64 Splitscreen engine (DOOM64-RE plus multiplayer) and its tools, as of the commit named in `game/SOURCE.md` |
| `platform/ctr/` | the 3DS layer: citro3d renderer, touch screen, input, audio, local wireless, saves |
| `platform/common/` | runs the N64 game on other hardware: display-list interpreter, texture cache, sound synthesizer |
| `platform/net/` | the lockstep protocol for local wireless |
| `tools/builder/` | the builder: `build3ds.py`, `builder_gui.py`, `ctrpack.py` (RomFS, `.3dsx` and `.cia` assembly), `engine/` |
| `scripts/` | build, data, engine and release scripts |

## Credits

See [CONTRIBUTORS.md](CONTRIBUTORS.md). Doom 64 is © id Software / Midway. This project contains none of its data.

## Licence

GPL-3.0, as DOOM64-RE. See [LICENSE](LICENSE). The LIMEWAR levels are CC0
([game/tools/patcher/data/LICENSE-LIMEWAR.txt](game/tools/patcher/data/LICENSE-LIMEWAR.txt)).
