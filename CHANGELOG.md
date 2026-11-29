# Changelog

All notable changes to Doom 64 Multiplayer for 3DS are listed here. The format follows
[Keep a Changelog](https://keepachangelog.com/en/1.1.0/), and versions follow
[Semantic Versioning](https://semver.org/spec/v2.0.0.html). A version covers the builder and the engine it ships.
Each section becomes the notes of its GitHub Release.

## [Unreleased]

## [1.0.0-beta.1] - 2026-11-29

First public pre-release: the Doom 64 Splitscreen multiplayer mod on the Nintendo 3DS. Bring your own Doom 64 (USA)
ROM; the builder makes `Doom64MP.cia` and `Doom64MP.3dsx` from it.

Single-console play (campaign and Bot Match) is tested on hardware. **Local wireless play between consoles is not
tested yet**; that is what stands between this and 1.0.0.

### Added

- Bot Match on one console: deathmatch, co-op, Team Deathmatch and Capture the Flag with up to three bots, DM flags,
  mutators, frag/capture/time limits.
- Local wireless for 2-4 consoles, hosted and joined from the main menu, with PsyDoom 3DS's link indicator.
- Campaign with saved games (Save Game in the pause menu, Load Game in the main menu) besides the original passwords.
- Touch-screen menus; the automap on the touch screen in play (drag to pan, SELECT for lines or textures); the
  scores on the top screen while paused in multiplayer.
- Stereoscopic 3D with the 3D slider; widescreen; up to 60 fps on New 3DS.
- PsyDoom 3DS's control schemes (Modern, PSX, PSX Alt) and autorun in Options > Controls; Blood: Red/Green and
  Show FPS in Options > Display.
- The 3DS profile name as the player name in multiplayer.
- The builder (window, console, and a one-file Windows `.exe`): checks the ROM, adds LIMEWAR and optionally the
  Brutal Doom 64 deathmatch maps with the N64 patcher's own code, and writes the `.cia` and `.3dsx` without
  devkitPro or makerom.
