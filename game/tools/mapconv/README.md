# mapconv

`mapconv` turns maps into native Doom 64 **N64** map lumps for the Doom 64 splitscreen mod. It accepts PC Doom / Doom 2 maps (vanilla binary format) and Hexen/ZDoom-format maps (Brutal Doom 64 deathmatch). It also adds coop and deathmatch starts to the original Doom 64 maps.

It is pure Python 3 (standard library only), so it can ship with the ROM patcher. It targets the DOOM64-RE engine's map format and limits (`p_setup.c`, `r_local.h`, `p_spec.*`).

**Private folder.** `romdata/` holds the DOOM64.WAD extracted from the ROM, plus caches derived from it. `out/` holds converted third-party maps. Both folders are git-ignored. Never copy either one to the public repo.

## Quick start

```sh
cd tools/mapconv
# full N64 WAD: originals (+MP starts), LIMEWAR -> MAP40-50, BD64 DM -> MAP60-68, MPINFO
python mapconv.py buildwad --d64 romdata/DOOM64.WAD --out out/DOOM64.WAD \
    --limewar path/to/LIMEWAR.wad \
    --bd64 "path/to/Brutal Doom 64" \
    --reports out --preview
python mapconv.py report --out out --calibrate      # out/REPORT.md
```

### Other commands

| command | what it does |
|---|---|
| `convert --set limewar --source LIMEWAR.wad --out out/limewar` | Converts one map set. Writes `MAPnn.lmp` (compressed lump payload), `<set>.json` metadata, `MPINFO.txt` and `preview/*.png`. |
| `convert --set bd64 --source "<BD64 install dir or pk3>" --out out/bd64` | Same for Brutal Doom 64. It searches the directory for the pk3/wad that holds `64DM1`. |
| `starts --out out/starts [--maps MAP01,MAP02]` | Adds MP starts to the original maps and writes previews plus `starts.json`. |
| `validate [--wad out/DOOM64.WAD] [--maps ...]` | Parses every MAPnn lump of a WAD, then runs the structural and limit checks, including the player start fit check. |
| `clearance --wad W [--maps ...] [--strict]` | Lists places the PC player reaches that the Doom 64 player cannot (see "Player size"). |
| `report --out out [--calibrate]` | Writes the Markdown summary. `--calibrate` also round-trips and measures the 33 original maps. |

`--d64` defaults to `romdata/DOOM64.WAD`. To extract the WAD from the ROM (US v1.0 `.z64`), copy offset 0x63D10, length 0x5D18B0. The offsets come from `DOOM64-RE/doom64/Tools/dm64ex.c`.

### Python API for the patcher

```python
from mapconv import api
metas, starts = api.build_wad(original_wad, out_path, limewar_wad, bd64_dir_or_None,
                              outdir=None, preview=False, place_original_starts=True)
meta = api.convert_set("limewar", source, d64_wad, outdir=None)   # meta["maps"][i]["_lump"] = Lump
text = api.mpinfo_text([meta])
from mapconv.starts import place_starts   # place_starts(n64map, mapname="MAP05") -> report
```

## Output

### Map lumps

Each map is a `MAPnn` lump. Its payload is a small IWAD holding `MAPnn THINGS LINEDEFS SIDEDEFS VERTEXES SEGS SSECTORS NODES SECTORS REJECT BLOCKMAP LEAFS LIGHTS MACROS`. Record layouts are documented in `mapconv/n64map.py`.

The payload is compressed with the D64 codec (adaptive Huffman + LZ, as in `DecodeD64`). The name's first byte gets 0x80 and the directory size is the uncompressed size, exactly like the original MAP01–MAP33. Lumps are 4-byte aligned.

`buildwad` keeps the original lump order and inserts the converted maps plus `MPINFO` right after `MAP33`. MAP01–MAP32 are re-encoded only because starts were added. MAP33 (the title map) is untouched.

### Map numbers

These numbers follow the contract with the engine side:

| set | maps |
|---|---|
| LIMEWAR MAP01–MAP11 | MAP40–MAP50 |
| BD64 `64DM1–7, 64DM11, 64DM25` | MAP60–MAP68 |

Numbers 34–39 and 51–59 are reserved. `W_OpenMapWad` builds the lump name from `MAP%02d`, so 99 is the ceiling.

### Metadata (`<set>.json`, one per set)

```jsonc
{ "set": "limewar", "episode": "Limewar", "flags": "dm", "credit": "...", "source": "LIMEWAR.wad",
  "first_map": 40, "last_map": 50,
  "maps": [ {
    "lump": "MAP40", "mapnum": 40, "source_map": "MAP01", "name": "Hangway",
    "music": 96,                 // Doom 64 music sequence (MapInfo[].MusicSeq; level music = 93..112)
    "sky": 3, "sky_flat": "F_SKYC", "sky_desc": "orange clouds + mountains",
    "next": 41, "secret": 0,     // 0 = end of episode / none
    "size": {"raw": 58984, "compressed": 27789, "zone_estimate": 162822},
    "stats": {...counts...}, "visibility": {"max_subsectors": 87, "max_sprites": 22, ...},
    "fixes": [...], "warnings": [...], "errors": [...],
    "dropped_things": {"type": {"count": n, "why": "..."}}, "dropped_specials": {...},
    "approximated_specials": {...}, "textures_guessed": {"NAME": "D64NAME (how)"},
    "starts": {"added": [{"type", "x", "y", "angle", "how"}], "existing": {...}} } ] }
```

### `MPINFO` lump

The lump is ASCII text with CRLF line endings, uncompressed. It is consumed by the engine at boot.

```
episode "Limewar" 40 50 dm
map 40 "Hangway" music 96 next 41 secret 0
```

### Sky and music

The sky is not listed in MPINFO. Each converted map uses exactly one sky flat, F_SKYA..K (sky 1..11). Stock `P_LoadSectors`/`R_SetupSky` picks it up from the ceiling flat index.

Music and sky are assigned deterministically from `data/sets/<set>.json`:
- **Music:** `music_pool`, `music_offset`, `music_stride` (default stride 7 over the 20 level tracks, so no two adjacent maps share a track).
- **Sky:** `sky_pool`, in order (LIMEWAR uses all 11 skies once).
- **Per-map overrides:** `overrides: {"MAP03": {"music": 100, "sky": 4, "name": "...", "next": 0, "secret": 0}}`.
- **Coloured lighting:** `"auto_colors": true` (or `convert --auto-colors`) adds Doom 64-style sector colours where the PC map shows a coloured light source: glowing floors (lava, nukage, blood, water, flesh), red/amber/green/blue light fixtures, fire/blood/slime falls, flesh walls and green marble, a whole room at a time when its cues agree (`mapconv/autolight.py`). LIMEWAR has it on; BD64 maps keep their own colours. Off, the output is unchanged.

## Design

| step | module | notes |
|---|---|---|
| WAD I/O, N64 directory semantics | `wad.py` | A compressed lump's stored length runs to the next lump's filepos (as in `W_ReadLump`). |
| D64 / Jaguar codecs | `d64codec.py` | Ported from `decodes.c`. The Huffman frequency table must wrap like C `short`. The original MAP07 does not decode otherwise. The encoder is greedy LZ with lazy matching: about 1% larger than GEC's encoder and decodes byte-exact. |
| N64 map model / parser / writer | `n64map.py` | All 33 original maps round-trip to identical lump bytes. |
| PC map reader | `pcmap.py` | Doom and Hexen binary formats. Also reads the ACS `SCRIPTS` source when present. |
| Conversion | `convert.py`, `specials.py`, `acs.py` | See below. |
| Node builder | `nodebuild.py` | Builds the BSP from scratch; the PC nodes are never reused. |
| Limits / auto-fixes | `limits.py`, `api.autofix` | See "Engine limits found". |
| Validation | `validate.py` | Index ranges, seg coverage, leaf seg sets, leaf vertex chaining, convex clockwise leaves, BSP point-location of every leaf centroid, closed sectors, blockmap lists, things inside the map, macro references. |
| Previews | `preview.py` | Floors filled with the average colour of the assigned Doom 64 flat. Sky sectors are tinted blue, liquids coloured, damaging floors hatched. Specials are yellow, switches orange. Starts: P1 green, coop cyan, DM magenta; auto-placed starts get a white ring. |
| MP start placer | `starts.py` | See "Multiplayer start placer". |
| Start fit check / repair | `spawncheck.py` | See "Start fit check". |

### Node builder

- Segs come from linedefs. Partitions are integer linedef lines, because N64 nodes store int16 partitions.
- Partitions are chosen by cost `8*splits + |front-back|` over a deterministic sample of 48 candidates.
- A set becomes a subsector when it is convex and contains a single sector.
- **LEAFS** (the per-subsector convex polygon Doom 64 renders floors from, and the only place walls are drawn from):
  1. Clip the map box by every partition half-plane on the way down, then by each seg's front half-plane.
  2. Cut the polygon edges at seg endpoints.
  3. Emit `(vertex, seg|-1)` clockwise, with each seg running vertex[i] → vertex[i+1], as the originals do.
- Leaves over 32 vertices (the `R_RenderPlane` clamp) are split with a chord.
- Node bounding boxes come from the leaf polygons, so open floors are never culled.
- BLOCKMAP is standard, with identical block lists shared. REJECT is all-visible, which is valid and only disables the sight shortcut.

### Textures

Doom 64 has one index space: T_START..T_END in DOOM64.WAD, 503 entries, with walls and flats mixed.

**Source of truth: `data/texture_map.json`.** Entries with a `why` are hand-picked (written by
`tools/texmap_hand.py`, which you can edit and re-run, or edit the JSON directly). Plain strings are
automatic image matches for Doom 2 names that no converted map uses yet. Resolution order (`texmap.py`):

1. **Switches** (`switches`): a Doom 64 switch overlay (SWX A/B pair) plus the wall behind it.
2. **Name** (`walls` / `flats`): hand picks by name and family.
   - Step risers (STEP*) → Doom 64 riser art.
   - Supports and trims → 32px Doom 64 supports.
   - Door tracks → CTRAK*; key-coloured frames → *TRAKA.
   - Lights → light strips. Liquids → Doom 64 liquids.
   - Screens → SMON*. Crates → CASF80. Faces → Doom 64 faces.
   - Family rules for the rest (BRICK* → brick, GRAY* → grey stone, ...).

   An entry can carry per-role picks: `step`, `pitedge`, `pitedge_<liquid>`, `door`, `mid2`, `pitedge_keep`.
3. **Role from map context** (`roles.py`, rules in `role_rules`):
   - `pitedge`: the lower wall of a liquid pit. It uses what Doom 64's own maps put around that
     liquid (`tools/mine_d64_roles.py` → `data/d64_role_vocab.json`), chosen by liquid and by the
     theme of the wall pick. Examples: nukage + castle → C201, nukage + tech → SFLATBF,
     water + castle → C8, lava + tech → SPACECD.
   - `step` (lower part ≤ 24 units): the wall pick is kept if it is a plain 64-wide texture or one
     Doom 64 uses on risers. Narrow trims and decorative art are replaced by the closest Doom 64 riser.
   - `door`: a door face that is not door art gets the closest Doom 64 door. This only affects BD64;
     Doom 64 also uses plain walls on doors, so those stay.
   - `mid2`: a 2-sided middle becomes a masked grate or bars only when the PC art is see-through.
     Opaque pictures stay solid.
4. **Patterns**, then **image match**, then **defaults**. The image match weighs colour, structure,
   edge energy and size/aspect, and excludes decorative and special Doom 64 art.

**Riser alignment.** Doom 64 risers show the top rows of their art (yoff 0, lower unpegged), which is
where the trim or band is. For step and pit-edge lowers with no upper part, the converter sets yoff to 0
and clears `ML_DONTPEGBOTTOM`. BD64 textures that are the identical Doom 64 art keep their offsets.
Each map's report logs how many risers were re-aligned.

**Switches.** Doom 64 does not draw a switch from the wall texture. It draws a separate 32x32 `SWX*`
overlay centred on the line, at a height set by the side's row offset (`R_WallPrep`: one-sided top =
floor + rowoffset + 48, lower top = back floor + rowoffset - 16, upper top = back ceiling + rowoffset + 48).
The converter used to write row offset 0, so every overlay sat 16-48 units above the floor wherever the
PC button was. In BD64's 32-unit switch alcoves the top half stuck out above the alcove (the Simple Death
exit switch). `Converter.place_switch` now finds the button as the pixels that differ between `SW1xxx`
and `SW2xxx` inside the part of the texture the wall shows (PC pegging and offsets), centres the overlay
on it, and always keeps it inside the wall part. Without source art (LIMEWAR uses only IWAD textures)
the button box comes from `data/pc_textures.json` (sizes and button boxes of the Doom / Doom II textures,
numbers only, made by `tools/mine_pc_textures.py --iwad DOOM2.WAD --iwad DOOM.WAD`).
**Use height.** Doom 64 also refuses a switch whose overlay centre is not between the player's feet and
64 units up (`P_CheckUseHeight`, `p_map.c`; PC Doom has no such test). The overlay is therefore pulled
into 8-56 units above the front floor while it stays on the wall part; a part that is never drawn (no
upper/lower at all) is placed freely. The LIMEWAR Costanza's Canyon exit sat at the top of a 120-unit
lower wall (centre 72 units over the floor) and could not be used. When the button is the very art of a Doom 64 switch (BD64's switch
textures are atlases of D64 switch art, 256x128), that A/B pair replaces the table pick; both states
must match. Example: Simple Death's exit shows the demon face of `SWXCKLB`, not the `SWXSFA` panel.

**Upper-unpegged middles.** PC Doom ignores `ML_DONTPEGTOP` on middle textures. Doom 64 does not: it
anchors such a middle to absolute height 0 (texture row = rowoffset - z), so the art shifts by the
ceiling height (Simple Death's pillars by the exit: 40 rows against their neighbours). The flag is
cleared on one-sided lines and on 2-sided lines with no upper part. Where an upper part needs the flag,
a side whose middle is its only part gets the row offset that puts the same row at the lower ceiling.

**Partial 2-sided middles.** PC Doom draws a 2-sided middle once, without vertical tiling: a 64-tall
grate under the top of a 184-tall arch is a band, and the rest of the arch is open. Doom 64 tiles a
masked middle over the whole opening (`R_WallPrep` draws it from the lower ceiling to the higher
floor), so LIMEWAR Slime Time's arches were filled with grate down to the floor although the player
walks through them. On lines without `ML_BLOCKING`, a middle whose PC image leaves more than 8 units of
the opening uncovered is dropped (texture height from the source art or `data/pc_textures.json`,
position from the PC pegging rules). On blocking lines it is kept, since a fence filling the gap matches
what the line does. Affected: LIMEWAR MAP47 (10 lines, BRNSMAL1/2) and MAP48 (4 lines, MIDGRATE).

**Sky below the horizon.** Doom 64 does not draw sky ceilings. The sky is a backdrop that covers the view
only down to about the horizon (`R_RenderSkyPic` bands end 8 / 50 px below it, the cloud and fire quads
at it), and an upper wall is never drawn when the back ceiling is sky (`R_WallPrep`). PC maps use sky
hacks: a closed sky sector as the top of a boundary wall, or a sky void as the bottom of a pit, next to an
area with a higher ceiling. Where that low sky ceiling is below (or less than 32 units above) the eye of
a player in any walkable sector within 2048 units, the sky would be needed below the horizon, where
Doom 64 draws nothing: hall-of-mirrors at the bottom of the sky (LIMEWAR Alive Complex's lava-sea border
void at -384, Satan's Coney Island's 480 boundary seen from the 448 towers). The low sky sector is
raised until the sky starts 32 units above every nearby eye (never above the higher neighbour's
ceiling), so its own walls rise just that far and the rest of the sky picture stays visible; a void
or wall top nobody stood in takes the neighbour's light, since its walls are now seen. Lines that
were impassable before (opening < 56) become `ML_BLOCKING`, so a void stays a wall.

**Brutal Doom 64.** `data/bd64_texture_map.json` (built by `tools/build_bd64_texmap.py`) identifies
BD64's hashed names by pixel comparison with DOOM64.WAD. About 240 of ~380 names are the exact
Doom 64 art.
- Art that is not Doom 64 art is matched by absolute colour plus pattern. This covers BD64- and
  Absolution-only textures, and Doom 2 names that BD64 reuses for its own art, such as BFALL1 or FIREMAG1.
- Hand fixes live in `texture_map.json` → `bd64_overrides`.
- The BD64 table overrides the Doom 2 meaning of a name.
- Door and mid2 role picks are baked into the table, so a patch-time run without a Doom 2 palette
  gives the reviewed result.

**Untextured parts.** Doom 64 draws texture 0 (`?`, a green placeholder with red text) wherever a wall part
has no texture. GZDoom and vanilla Doom hide some of these, so the converter fixes them after the line pass:
- **One-sided 2-sided middles.** Doom 64 sets `ML_DRAWMASKED` per line and draws each side's own middle,
  so the bare side shows `?`. If the bare side can be seen, the middle is copied to it. If the textured
  side faces a closet no player fits in, the middle is dropped instead. Example: the mouth of a Simple
  Death dart slot had a picture on its closet side only.
- **Empty (`-`) parts Doom 64 would draw**: one-sided middles, uppers under a lower non-sky ceiling, and
  lowers. Parts next to a sector that a special or macro moves count too. Each is filled from the side's
  own parts, else the sector's most used wall, else its neighbours'. Example: the walls of the BD64 dart
  closets, seen through the see-through slot pictures.

**Review.** `tools/texreview.py` renders one contact sheet per converted map, plus set-wide pages,
into `out/texreview/<set>/`. Each entry shows the PC art, the Doom 64 pick, its roles and the reason.
`TEXTURE_CHANGES.md` lists every mapping that changed in the November 2026 rework (before → after,
with reasons).

### Lighting

PC light level L maps to a Doom 64 colour index `10 + 118*(L/255)^1.6`. This is calibrated on the originals, whose sector colours sit mostly between 15 and 100. Plain levels use the built-in greys (index < 256).

Tinted colours become LIGHTS entries (index 256+):
- liquids are tinted (nukage green, water blue, lava and blood red, sludge brown);
- BD64 `Sector_SetColor` calls in the ACS enter scripts are applied per tag.

All 5 colour slots (floor, ceiling, thing, upper wall, lower wall) get the same colour.

### Specials (`specials.py`)

- **Vanilla line specials** become a Doom 64 action plus `MLU_USE/CROSS/SHOOT/REPEAT` and key bits. This covers doors (incl. locked and blazing), lifts, floors, stairs, plats, ceilings/crushers, strobe, exit / secret exit, teleport and monster teleport.
- **Teleports.** Doom 64 matches the line tag against the destination's *tid*, so destinations in tagged sectors get `tid = tag`.
- **Scrollers** (48 / 85, Hexen 100–103) become `ML_SCROLL*` flags.
- **Dropped** (logged): donut, raise-ceiling-to-highest, light-change specials, Boom generalized types.
- **Sector specials:** flicker / strobe / glow / fire flicker / sync map to Doom 64 specials. Damage 5/10/20 maps to `MS_DAMAGEX5/10/20`. Secret maps to `MS_SECRET`. Hexen / Boom damage and secret bits are decoded.
- **Hexen:** `Door_*`, `Floor_*`, `Plat_*`, `Ceiling_*`, `Teleport`, `Exit_*` and `Stairs` are mapped. Approximations are logged. Slopes, 3D floors, translucency, cameras, `Thing_Spawn` and scripts with real control flow are dropped and logged.
  - **By-value movers** (`Floor_Raise/LowerByValue`, `Ceiling_Raise/LowerByValue`, `Plat_Up/DownByValue`) become a small MACRO: set the global integer (204), then a Doom 64 custom mover (212/228, 210/226, 236-239). The height is exact.
  - **Locked doors** (`Door_LockedRaise`) in deathmatch-only sets lose their key: keys never spawn in deathmatch (`MF_NOTDMATCH`), so the door would never open.
- **ACS scripts** (`acs.py`, BD64):
  - `ACS_Execute` → a Doom 64 MACRO, or a plain line special when the script is one action. `delay(n)` becomes a delay thinker (203) between macro batches.
  - **Dart traps.** `Thing_Projectile(tid, type, angle, ...)` becomes special 202 (Invoke Dart), as in Doom 64's own MAP09/MAP32. Each map spot with that tid becomes an `MT_DEST_PROJECTILE` (2050) facing the projectile angle, 32 units up. Spots fired together share one new tid (2000+). A script that only fires darts becomes a plain `202 | CROSS | REPEAT` line, so no macro is needed (Doom 64 runs one macro at a time).
  - **Enter scripts** run once at map start, and Doom 64 has no map-start trigger. Their floor/door/ceiling moves are applied to the sector heights, and `Light_Strobe` becomes a strobe special. This opens the BD64 DM arenas, such as the four gates of Simple Death.
  - Monster-wave idioms (`Thing_Spawn` plus `While(ThingCount(...) > 0) delay(n);`) are single-player progression. In these deathmatch sets no waves spawn, so the waits count as satisfied and the spawns are dropped (logged).
- **Exits.** A normal exit leads to gamemap+1. A `next` that differs is routed through special 124 (secret exit, tag = target map).

### Things

- Doom 2 numbers mostly carry over unchanged.
- **Monsters without a Doom 64 equivalent:** chaingunner → shotgun guy, SS → zombieman, arch-vile → baron, revenant → hell knight, spider mastermind → cyberdemon.
- **Decorations** map to Doom 64 props. Barrels → 1001.
- **Dropped:** Keen, boss brain / shooter / target.
- **BD64 extras:** trees, gargoyles, torches and impaled heads map to props; the Unmaker spawner becomes the laser weapon (84). ZDoom helper things (map spots, dynamic lights, sound environments, BD64 effect spawners, starts 5–8) are dropped and logged.
- **Flags.** Hexen flags convert to `MTF_MULTI`, `MTF_NODEATHMATCH` and `MTF_NONETGAME`. Starts get all skill bits.

### Player size (`clearance.py`)

The Doom 64 player is radius 19, height 64; the PC player radius 16, height 56 (and use range 70 vs 64).
- **Converter fix (`fix_vertical`):** a sector 56-63 units tall that a PC player walks into, or a
  2-sided walkable opening 56-63 tall, gets its (lower) ceiling raised to give 64. Never more than 8
  units, never on moving sectors. Example: LIMEWAR Costanza's Canyon sector 230 (40 -> 48), the
  hanging exit sign in front of the exit door. When the raised sector is a block hanging inside one other sector,
  that sector's ceiling goes up by the same amount (Costanza's Canyon sector 227, 56 -> 64), so the strip of wall
  between them (the sign itself) keeps its height.
- **Converter fix (doors):** a door opens to the lowest surrounding ceiling - 4, so a walk-in door between
  sectors 60-67 units above its floor opens to only 56-63. The surrounding ceilings that limit it are
  raised (up to 8 units, never on moving sectors) so the door opens to 64.
- **Converter fix (`fix_props`):** a solid decoration that leaves a 32-37 unit gap to a wall or ledge
  (the PC player passes, the Doom 64 player does not) is moved straight away until the gap is 39, when
  the new spot stays in the same sector and narrows no other gap.
- **Report:** `python mapconv.py clearance --wad out/DOOM64.WAD [--maps ...]` flood-fills each map on an
  8-unit grid with both hulls (engine collision rules, doors open, lifts spanning their range,
  teleports) and lists (a) passages that split an area the PC player can walk into parts the Doom 64
  player cannot get between in any way (each part at least 3072 square units; the cut is re-checked on a
  2-unit grid), and (b) use lines the PC player can use but the Doom 64 player cannot (out of range,
  or `P_CheckUseHeight` fails from every spot in range). Narrow gaps between walls are reported, not
  changed: widening them would move walls.

### Reachability (`reach.py`)

A directed graph of the 8-unit cells where the Doom 64 player fits (radius 15 on the grid, so no real
spot is missed): walking needs a step up of at most 24 and a 64-unit opening; drops are one-way; doors
are open (all keys are given in deathmatch); lifts and floor movers span their lowest to highest
neighbouring floor; teleport lines (also inside macros) lead to their destination. The **main arena** is
the largest strongly connected component. `Reach(m, strict=True)` keeps remotely triggered doors and
bars closed, as in a deathmatch with "DM Trigger Fixes" off.

## Engine limits found (DOOM64-RE) and what mapconv does

| limit | source | handling |
|---|---|---|
| Seg length stored as `(short)(len*16)`, so < 2048 units | p_setup.c P_LoadSegs | **Auto-fix:** linedefs ≥ 2000 units are split, with sidedefs duplicated and x-offsets kept continuous. Happened on LIMEWAR MAP07 (8 lines). |
| Floor/ceiling polygon clamped to 32 verts | r_phase3.c R_RenderPlane | Node builder splits big leaves. Max leaf in all outputs: 19 verts. |
| Walls drawn only from leaf segs | r_phase3.c R_RenderWorld | Validator checks every seg is in its leaf. |
| `MAXSUBSECTORS 256` visible per frame (extra silently not drawn) | r_local.h / r_phase1.c | Estimated per map. **Auto-fix:** over budget triggers a BSP rebuild with higher split cost. See note below. |
| `MAXVISSPRITES 256` | r_local.h | Estimated per map. **Auto-fix:** over budget drops decorative things. Max seen: 101. |
| int16 coordinates / node partitions / bbox | p_setup.c, Vtx | **Auto-fix:** maps out of range are re-centred. Partitions are integer. |
| BLOCKMAP offsets int16 → ≤ 32767 words | p_setup.c | Identical lists shared; checked. |
| doomednum < 4096; unknown type is `I_Error` | p_setup.c / p_mobj.c | Checked. **Types 2, 3, 4 and 11 are not in stock RE mobjinfo**: the MP engine must handle them. |
| MAXPLATS 30 / MAXCEILINGS 30 active, overflow is `I_Error` | p_plats.c / p_ceilng.c | Checked per trigger and for perpetual plats. |
| `heightlist[20]` without bounds check | p_spec.c P_FindNextHighestFloor | Sectors moved by 119/22 with > 20 neighbours are flagged. |
| Line special ≥ 256 needs that macro | p_setup.c | Checked. |
| Zone heap 0x26B510 shared with caches; `I_Error` if < 64 KB left after load | mem_heap.c / p_setup.c | Size and zone estimate reported. Every converted map is below the largest original: raw ≤ 214 KB vs MAP31 257 KB. |
| `MAP%02d` lump names (≤ 99), password stores 6 bits (≤ 63), `TOTALMAPS 33` / `LASTLEVEL 34` | w_wad.c, m_password.c, doomdef.h | Engine side: map table, passwords and warp menu need extending. |

**Note on the visibility estimate.** It counts subsector centroids reachable by straight lines that cross no solid or closed line, inside the worst 90° wedge. It ignores height occlusion, so it over-counts. The originals reach 297 (MAP31), so the budget is set to 300. The converted maps peak at 208 (BD64 MAP64); LIMEWAR peaks at 169.

## Multiplayer start placer (`starts.py`)

The rules are based on measurements of the 68 Doom 1/2 IWAD maps (`tools/measure_starts.py` → `data/start_stats.json`):
- Coop starts sit a median 91 units from P1 (quartiles 64/91/122). 82% face the same way as P1. Only 21% form a straight row, so a cluster is used.
- DM maps have 5–7 starts (range 4–11), about 0.81 per million square units of sector area.
- DM starts sit 555/846/1226 units from the nearest other start, 48/72/128 units from walls, and 316/672/1041 units from the nearest weapon.

### A spot is valid when

- it is inside the map (BSP lookup plus the leaf polygon);
- its sector is not damaging, not secret, and not a door or lift;
- it has at least 56 units from floor to ceiling;
- it is at least 16 units clear of walls, ledges (step > 24 or a closed opening) and solid things;
- it is not on another start or a teleport destination;
- it is reachable from P1. The sector graph goes through passable openings, doors, lifts and movers (including those triggered by Doom 64 macros) and teleporters. Key-locked areas are used only as a last resort. If the graph reaches less than 20% of sectors (scripted progression), the check is relaxed and a note is logged.
- **deathmatch starts only:** it lies in the main arena (`reach.py`), so a player can leave and come back,
  and it is 256+ units from every exit line. Spots that are also in the strict main arena (not depending
  on remotely triggered doors or bars, i.e. on "DM Trigger Fixes") score higher. Before this rule, auto-placed starts could be
  inescapable, e.g. Doom 64 MAP25 Cat and Mouse (992,-448) in a 144-cell pocket.
  `validate` reports a deathmatch start outside the main arena as an error.

### Placement

- **Coop:** ring offsets around P1 at 64–256 units (behind, sides, diagonals), then a 32-unit grid fallback. Coop starts face P1's angle.
- **DM:**
  - The target is 4–10 starts, from reachable area × 0.81/Mu².
  - Candidates are leaf centroids plus extra samples in big leaves, with wall clearance of at least 32.
  - Starts are chosen greedily by farthest point. The score favours distance to other starts, wall clearance, and a weapon 150–1000 units away. It penalises locked areas and liquids.
  - Minimum spacing relaxes from about 500 down to 96 only if needed.
  - Each DM start faces the longest open direction.
- **DM-only maps without P1** (BD64): P1 is created on the most central DM start.
- **Existing starts** are honoured.
- **Hand fixes:** `data/start_overrides.json`, keyed by map lump name: `add`, `skip_auto`, `dm_count`.
- **Previews:** `out/doom64/preview/MAPnn_starts.png`. Added starts are ringed.

### Start fit check (`spawncheck.py`)

A player spawned where its collision box does not fit cannot move until it is killed: every move starts
from a box that already fails `PM_CheckPosition`. Example: the BD64 MAP62 deathmatch start at (-816,-1264)
overlapped a ledge 64 units higher. The placer's own 16-unit circle test and the source maps' starts
(GZDoom uses radius 16) do not guarantee a fit, so every map gets this check after the starts are placed:

- It repeats the engine test in 16.16 fixed point: box radius 19, height 64 (`MT_PLAYER`), step 24,
  spawn z = floor of the sector under the centre. Lines crossing the box (`PM_BoxCrossLine`) block when
  one-sided, `ML_BLOCKING` or a closed door; otherwise they narrow the opening (`PIT_CheckLine`). Solid
  props that are not shootable block too (shootable things are telefragged at spawn).
- A start that fails is **moved** to the nearest integer spot within 64 units (256 for player 1) where the
  box fits with a 1-unit margin, on the same floor and reachable in a straight walk. The angle is kept.
- If there is none, a coop start (2-4) or a deathmatch start is **dropped**, as long as 4 deathmatch
  starts remain (the engine puts missing coop players beside player 1). Otherwise it is logged as a warning.
- Good starts are never touched. Fixes are listed in the map's `fixes` and in `original_starts.json`.
- `validate` reports a start that does not fit as an error.

### Deathmatch-only items on the original maps (`dmitems.py`)

`buildwad` (and the patcher, through `api.build_wad`) adds extra weapons, ammo and powerups to MAP01-32
for deathmatch, unless `--no-dm-items`. Spots are 64-unit lattice points of the (strict) main arena,
not damaging / secret / liquid / door / lift, 24+ units from walls and ledges, 64+ from other things,
96+ from starts, 256+ from exits, and the player box fits. Placement is deterministic:
- weapons: about one per 0.4 million square units (3-8), farthest-point from the starts and every
  other weapon. Mix (rotated by map number): super shotgun, chaingun, shotgun, rocket launcher,
  plasma rifle; rockets/plasma become shotgun/chaingun on maps under 0.6 Mu².
- one BFG (even maps) or Unmaker (odd maps) on maps over 1.5 Mu², on the spot with the smallest total
  distance to the deathmatch starts;
- matching ammo 48-160 units from every heavy weapon and every other light one;
- one powerup (two over 1 Mu²): megasphere, invisibility, soulsphere, berserk, by map number.

The things carry the skill bits plus a new option bit, which the engine must check
(`P_SpawnMapThing` / `MP_SpawnThingFilter`), so single player and co-op never get them:
`MTF_DMWEAPON 0x2000` (weapon or its ammo; "DM Weapons") and `MTF_DMPOWERUP 0x4000` (powerup;
"DM Powerups"). Per-map lists are in `original_starts.json` (`dm_items`).

### LIMEWAR duplicate power weapons

A LIMEWAR map with two or more BFGs, chainsaws or berserk packs gets one of them turned into an
Unmaker (84) at the same spot, angle and flags: BFG first, then chainsaw, then berserk, the copy with
the highest thing index, at most one Unmaker per map, nothing when the map already has one
(`api.dup_to_unmaker`; on by default for the `limewar` set, `"dup_to_unmaker"` in a set JSON
overrides). Each change is in the map's `fixes`.

Starts fixed in the November 2026 build: Doom 64 MAP18 DM (-3023,450) -> (-3026,449), MAP19 coop 3/4
(3202,2178) -> (3190,2177) and (3134,2178) -> (3136,2167), MAP30 coop 4 (-32,-256) -> (-32,-260);
LIMEWAR MAP49 DM (+-464,1216) -> (+-468,1216); BD64 MAP61 DM (200,1800) -> (204,1800) and
(336,1464) -> (338,1462), MAP62 DM (-816,-1264) -> (-813,-1260) and coop 4 (379,232) -> (383,225).

## Validation status (last run)

- **Round trip:** all 33 original MAP lumps decode, parse and re-serialise to identical lump bytes.
- **Validator on the originals:** clean, apart from a few leaf centroids that sit on a partition boundary, and two genuine original-data quirks:
  - MAP02: subsectors 921 and 924 have a seg that is missing from their leaf;
  - MAP23: two mixed-sector subsectors.
- **Converted maps:** the 11 LIMEWAR maps and 9 BD64 DM maps have 0 structural errors, and every player and deathmatch start fits. The 52-map output WAD re-validates clean (except the MAP02 original quirk).
- **Full report:** `out/REPORT.md`, with per-map sizes, counts, fixes, dropped things and specials, guessed textures, and added starts.

## Limitations / open points

- REJECT is all-visible (valid, slightly slower sight checks).
- Texture vertical alignment can be off where a PC texture is replaced by Doom 64 art of another size (PC textures are often 128 tall, Doom 64's 64). Pegging is kept, except for the Doom 64 differences above (switch overlays, upper-unpegged middles).
- A switch overlay is always centred on its line (Doom 64 has no horizontal switch offset), so a button off-centre on a long line moves to the middle.
- Light-change specials, donut, raise-ceiling-to-highest, slopes, 3D floors and ACS scripts with loops or conditions (beyond the monster-wave wait) are dropped. BD64's plasma traps become Doom 64 darts (Doom 64 has no plasma trap).
- BD64 art that exists only in BD64 or the Lost Levels gets the nearest Doom 64 texture; see `weak-image` in the report.
- BD64 DM maps contain monsters and items exactly as BD64 places them. Monsters BD64 flags not-in-DM keep `MTF_NODEATHMATCH`; the engine must honour it.
- The visibility estimate is heuristic (see above).

## Files

```
mapconv.py                CLI
mapconv/                  library (api.py is the patcher entry point)
data/texture_map.json     PC Doom 1/2 -> Doom 64 textures (names only)
data/bd64_texture_map.json BD64 -> Doom 64 textures (names only)
data/sets/limewar.json, bd64.json   map-set configs (numbers, music/sky pools, overrides)
data/start_stats.json     IWAD start measurements
data/start_overrides.json per-map start fixes (template)
data/doom64_doomednums.json mobjinfo doomednums (from RE doominfo.c)
data/pc_textures.json     Doom / Doom II texture sizes and switch button boxes (numbers only)
tools/build_texmap.py, build_bd64_texmap.py, measure_starts.py, mine_pc_textures.py   dev tools
romdata/                  (git-ignored) DOOM64.WAD + derived caches + d64_contact.png texture sheet
out/                      (git-ignored) outputs, previews, REPORT.md
```

## Credits

- **LIMEWAR** by Vio, the romhack author, released as CC0 1.0 (public domain); see `tools/patcher/data/LICENSE-LIMEWAR.txt`.
- **Brutal Doom 64** by Sergeant Mark IV. It is based on Doom 64 Absolution (Kaiser) and GZDoom 64 (Nightshade).
- **Codec and format knowledge** from DOOM64-RE and D64TOOL (GEC / Erick Vasquez Garcia) and wadutil64.
