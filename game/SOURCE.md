# game/

The Doom 64 Splitscreen engine (DOOM64-RE plus the multiplayer mod) and its data tools: the same code as
[doom64-splitscreen](https://github.com/AgitationSkeleton/doom64-splitscreen), copied here from its development tree
(November 2026, after N64 release 1.0.2). It includes the Nintendo 3DS additions, which are compiled only with the 3DS
build's flags (`MENU_TOUCH`, `MENU_NETLOBBY`, `PAD_FIXEDLAYOUT`, `SAVEGAMES`, `WIDEVIEW`, `STEREO3D`) and are marked
`[3DS]` in the source, and a few changes that will reach the N64 mod in its next release.

- `doom64/`: the game.
- `tools/romtools`, `tools/mapconv`, `tools/patcher`: the data steps the 3DS builder reuses (ROM check and extraction,
  map conversion, the LIMEWAR pack-in `tools/patcher/data/limewar_maps.wad` (CC0), MPINFO).
