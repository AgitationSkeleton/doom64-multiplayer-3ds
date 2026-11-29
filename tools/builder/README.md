# Doom 64 Multiplayer for 3DS: builder

Builds the 3DS game (`Doom64MP.cia` and `Doom64MP.3dsx`) from your own Doom 64 (USA) dump. No Doom 64 data ships
with it. It works like the [N64 mod's patcher](https://github.com/AgitationSkeleton/doom64-splitscreen/tree/main/tools/patcher)
and uses its code for the game data, so both get the same levels.

## Quick start

**Window (recommended):** double-click `Doom 64 3DS Builder.pyw` (in the release zip) or run

```
python builder_gui.py
```

1. **Your Doom 64 (USA) ROM:** click *Browse...* and pick your dump. The builder checks it straight away and says if it
   is the wrong release or a bad dump.
2. **Options:** *LIMEWAR deathmatch levels* is on by default (hover it for details). Untick it to leave the LIMEWAR
   episode out.
3. **Save the 3DS files in this folder:** defaults to your ROM's folder.
4. Click **Build**. It takes under a minute. A message tells you when it's done or what went wrong.

On Windows there is also a one-file `doom64-3ds-builder-X.Y.Z.exe` on the releases page, which needs no Python.

**Console:**

```
python build3ds.py                                   # asks for everything
python build3ds.py --rom "Doom 64 (USA).z64"         # LIMEWAR on, output next to the ROM
python build3ds.py --rom "Doom 64 (USA).z64" --out D:\3ds --no-limewar
python build3ds.py --rom "Doom 64 (USA).z64" --bd64 "C:\Games\Brutal Doom 64"
python build3ds.py --version
```

## Installing on the 3DS

- `Doom64MP.cia`: install with FBI (custom firmware such as Luma3DS). It appears as *Doom 64 Multiplayer* on the HOME
  Menu. A newer `.cia` upgrades the installed one; saves and settings stay.
- `Doom64MP.3dsx`: copy it to `sdmc:/3ds/` and start it from the Homebrew Launcher.
- For sound, dump the DSP firmware once to `sdmc:/3ds/dspfirm.cdc` (DSP1). Saves, settings and a log go to
  `sdmc:/3ds/doom64mp/`.

## Details

- **ROM:** Doom 64 (USA), original release (revision 1.0). `.z64`, `.v64` and `.n64` byte orders all work. The builder
  checks the MD5 (`b67748b64a2cc7efd2f3ad4504561e0e` in `.z64` order) and rejects other releases and modified dumps.
- **LIMEWAR deathmatch levels (on by default):** eleven deathmatch levels by Vio, converted from Doom 2 to Doom 64 (maps
  40-50, the "Limewar" episode); the title screen plays bot matches on them. They ship already converted.
- **Brutal Doom 64 deathmatch maps (optional, under *Advanced*):** the builder converts the 9 deathmatch maps of
  [Brutal Doom 64](https://www.moddb.com/mods/brutal-doom-64) v2.0 from your own unzipped copy (it finds
  `skins\bd64mapsV2.pk3`). They are not included. Brutal Doom 64 is by Sergeant Mark IV.
- **How the files are made:** `engine/` holds the game built without data: a `.3dsx` and a `.cia` whose RomFS is a
  placeholder (see `engine/manifest.json` for the source commit). `ctrpack.py` builds a RomFS holding your data and
  attaches it to the `.3dsx` (as 3dsxtool does), and replaces the `.cia`'s RomFS, updating every size and hash that
  depends on it (as makerom would). No devkitPro, makerom or other tool is needed.
- **Safety:** the builder never changes your ROM. It writes only the two output files; scratch files go to a temporary
  folder that is deleted afterwards. It needs no network access and no admin rights.
- **Requirements:** Python 3.8 or newer, standard library only (the window uses tkinter, which comes with the
  python.org installers). The Windows `.exe` needs nothing.

The files it writes contain data from your ROM: keep them for yourself.
