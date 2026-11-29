# Doom 64 Splitscreen — patcher

Builds the playable ROM from your own Doom 64 (USA) dump. No Doom 64 data ships with it.

## Quick start

**Window (recommended):** double-click `patcher_gui.py`, or run

```
python patcher_gui.py
```

1. **Your Doom 64 (USA) ROM:** click *Browse...* and pick your dump. The patcher checks it straight away and says if it is the wrong release or a bad dump.
2. **Options:** *LIMEWAR deathmatch levels* is on by default (hover it for details). Untick it to leave the LIMEWAR episode out.
3. **Save the patched ROM as:** defaults to `doom64-splitscreen.z64` next to your ROM. Change it if you like.
4. Click **Patch**. It takes about a minute. A message tells you when it's done or what went wrong.

On Windows there is also a one-file `doom64-splitscreen-patcher.exe` on the releases page, which needs no Python.

**Console:**

```
python patch.py                                   # asks for everything
python patch.py --rom "Doom 64 (USA).z64"         # LIMEWAR on, output next to the ROM
python patch.py --rom "Doom 64 (USA).z64" --out my.z64 --no-limewar
python patch.py --rom "Doom 64 (USA).z64" --bd64 "C:\Games\Brutal Doom 64"
python patch.py --version
```

## Details

- **ROM:** Doom 64 (USA), original release (revision 1.0). `.z64`, `.v64` and `.n64` byte orders all work. The patcher checks the MD5 (`b67748b64a2cc7efd2f3ad4504561e0e` in `.z64` order). It rejects the European, Japanese and USA 1.1 releases, trimmed or modified dumps, and ROMs it has already patched.
- **LIMEWAR deathmatch levels (on by default):** levels by Vio, the romhack author. Eleven unique deathmatch levels converted from Doom 2 to Doom 64. They are maps 40–50 in the "Limewar" episode of the multiplayer menu, and the attract-mode bot matches use them. They ship already converted in `data/limewar_maps.wad`. If you turn them off, the multiplayer menu offers only the original Doom 64 and Secret Levels episodes, and the title screen plays the original demos.
- **Brutal Doom 64 deathmatch maps (optional, under *Advanced*):** the patcher can convert the 9 deathmatch maps of [Brutal Doom 64](https://www.moddb.com/mods/brutal-doom-64) and add them as the "Brutal Doom 64 DM" episode (maps 60–68).
  - These maps are third-party and **not included**.
  - Download Brutal Doom 64 v2.0 from ModDB yourself, unzip it, and point the patcher at the folder.
  - The patcher finds `skins\bd64mapsV2.pk3` and converts the maps on your machine, from your own copy.
  - Tested with `Brutal_Doom_64_V2.zip` (`bd64mapsV2.pk3`, 70,485,838 bytes, MD5 `6d72f5ee485da0856341ce8d11f8cdc2`).
  - Brutal Doom 64 is by Sergeant Mark IV. It is based on Doom 64 Absolution by Kaiser and GZDoom 64 by Nightshade.
- **Output:** a 16 MB `.z64` ROM.
  - Multiplayer needs the Expansion Pak; single player runs without it.
  - It works in emulators and on flashcarts.
- **Safety:**
  - The patcher never changes your ROM.
  - It writes only the output file you chose. Scratch files go to a temporary folder that is deleted afterwards.
  - It needs no network access and no admin rights.
- **Requirements:** Python 3.8 or newer, standard library only (the window uses tkinter, which comes with the python.org installers). The Windows `.exe` needs nothing.

## Controls

Every player starts on **Modern 2**:

| Input | Action |
|---|---|
| Analog stick | Turn and move |
| D-pad up / down | Move forward / back |
| D-pad left / right | Strafe |
| Z | Fire |
| L | Use; hold to run |
| R | Automap |
| B / A | Previous / next weapon |
| C-up | Super shotgun / shotgun |
| C-right | Chaingun / pistol |
| C-down | Rocket launcher / chainsaw |
| C-left | Unmaker / BFG / plasma rifle |

Each C-button picks a weapon group, as the D-pad does on the Xbox and 3DS ports. Press it again to cycle through that group.

The original Doom 64 controls are still there:

- **Single player and player 1:** Options > Control Pad. Choose Default 1–5, Modern 1 or Modern 2, or bind every action yourself.
- **Players 2–4:** choose a preset in the multiplayer setup menu.

Modern 1 is the same as Modern 2 except for these buttons:

- C-left is use.
- C-down opens the automap.
- C-up and C-right change weapon.
- R toggles autorun.

Settings saved by an earlier build switch to Modern 2 only for players still on the old untouched default. Layouts you picked or customised stay as they are.

## What goes into the ROM

| Part | Source |
|---|---|
| Engine code (`engine/engine.bin`) | This project, built with `doom64/Makefile.gcc` and packaged by `build_release.py`. It includes the N64 SDK's libultra and RSP microcode. |
| CIC boot code | Your ROM |
| DOOM64.WMD / WSD / WDD (music and sound) | Your ROM |
| DOOM64.WAD | Your ROM's WAD, plus: <br>• LIMEWAR maps 40–50 from `data/limewar_maps.wad`, if ticked (level data only, by Vio) <br>• Brutal Doom 64 DM maps 60–68, if you provide the install <br>• co-op and deathmatch starts on the original maps <br>• a blue player palette <br>• the `MPINFO` episode table, with the patcher version and options in its first comment line |

## Developer notes

### Engine

After building the engine, run `python build_release.py` to refresh `engine/`. The game data sits at fixed ROM addresses: sound data at 2 MB, the WAD after it. The engine binary therefore doesn't change with the WAD, and the patcher only appends data. Those addresses are recorded in `engine/manifest.json`, along with the commit the engine was built from.

### LIMEWAR pack-in

`data/limewar_maps.wad` holds the converted levels, so users don't need LIMEWAR.wad and the patcher doesn't run the converter on them. It contains:
- `MAP40`–`MAP50`: D64-compressed lumps, byte-identical to what `tools/mapconv` writes into DOOM64.WAD;
- `MPINFO`: the LIMEWAR episode block;
- `PACKINFO`: provenance, i.e. converter commit and per-map SHA-1.

Regenerate the pack after any converter change that affects LIMEWAR:

```
cd tools/mapconv
python mapconv.py convert --set limewar --source LIMEWAR.wad --out out/limewar   # or: mapconv.py buildwad ...
cd ../patcher
python make_limewar_pack.py            # packs tools/mapconv/out/limewar into data/limewar_maps.wad
python make_limewar_pack.py --check    # exit 1 if the pack no longer matches out/limewar
```

`make_limewar_pack.py --convert LIMEWAR.wad` runs the converter into a temporary folder and packs the result in one step. Test a patched ROM, then commit `data/limewar_maps.wad`.

### Multiplayer starts and items for the original maps

`data/original_things.json` holds the co-op and deathmatch starts and the deathmatch-only items the patcher adds to
MAP01-MAP32 (thing positions, types and flags only). Placing them takes over ten minutes of reachability analysis, so
it is done once:

```
python make_original_things.py "Doom 64 (USA).z64"          # or a DOOM64.WAD extracted from it
python make_original_things.py "Doom 64 (USA).z64" --check  # exit 1 if the file is out of date
```

Run it again after changing the start or item placer (`tools/mapconv/mapconv/starts.py`, `spawncheck.py`,
`reach.py`, `clearance.py`, `dmitems.py`). Without the file, or for a map it does not match, the patcher places them
itself.

### Tests without a visible window

```
python patcher_gui.py --describe                         # widget layout, tooltip text, defaults
python patcher_gui.py --selftest ROM OUT.z64 [--no-limewar] [--bd64 DIR]
```

`--selftest` drives the real window code with the window withdrawn: ROM check, default output, options, worker thread, progress and the result message. It exits 0 on success.

### Windows .exe

`python build_exe.py` builds `dist/doom64-splitscreen-patcher-<version>.exe` with PyInstaller (`pip install pyinstaller` first). It bundles only git-tracked files plus `engine/`. See `RELEASING.md` at the repository root.
