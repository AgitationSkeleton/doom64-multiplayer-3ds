# Changelog

All notable changes to Doom 64 Multiplayer for 3DS are listed here. The format follows
[Keep a Changelog](https://keepachangelog.com/en/1.1.0/), and versions follow
[Semantic Versioning](https://semver.org/spec/v2.0.0.html). A version covers the builder and the engine it ships.
Each section becomes the notes of its GitHub Release.

## [Unreleased]

## [1.0.1] - 2026-12-04

### Fixed

- Co-op: keys and other items lying on the same spot could not all be picked up. Doom 64 picks up one item per
  move, and a key that stays for the other players hid whatever lay under it. On MAP03 the blue key, rocket launcher,
  soul sphere and red key share one spot, so the red key could never be taken. Items that a player already has and
  that stay for the others (keys; weapons with Weapon Stay) are now passed over, so the items underneath can be
  picked up. This applies to every map.
- Co-op: an item's pickup trigger now runs when the first player takes it, as in single player. Before, items that
  stay (keys, Weapon Stay weapons) never ran their trigger (MAP03's rocket launcher, MAP01's blue key).
- Co-op: standing on a key you already have no longer picks it up again every tic, which turned the screen solid
  yellow.
- Capture the Flag: a flag whose base was on a weapon or another item could not be taken (LIMEWAR's Twelve-Gauge
  Terrace, Slime Time and Satan's Coney Island Disco Palace). Items on a base are now moved aside onto the same floor
  at the start of the map.
- Pressing next or previous weapon at the end of the weapon list no longer lowers and raises the weapon in hand (the
  Unmaker "switched" to itself).
- A level listed in MPINFO but missing from the game data no longer crashes the game; it is left out of the list.
- The Options screen shows this release's version (it showed the N64 mod's).

## [1.0.0] - 2026-11-29

First full release. Local wireless play is now tested on hardware (a 2DS XL hosting a 3DS XL).

### Added

- Kill messages (obituaries) in the message line, in ZDoom's wording ("%k unmade %o" for the Unmaker), with player
  names in their player or team colour. They take priority over item pickup messages; Capture the Flag events take
  priority over them.
- Spawn Protection DM flag: off by default, up to 10 seconds; it ends when the player fires.
- Co-op: keys are shared with everyone when picked up, and the demon keys stay for the rest of the play session.
- Capture the Flag on the LIMEWAR maps Dwayne Go and Too Far: the bases are swapped so each team starts at its own
  colour; on Dwayne Go the berserk becomes a second Unmaker and the exit room's items are removed, and on Too Far the
  exit room is emptied for symmetry.
- LIMEWAR has coloured lighting where its own textures show a coloured light source (lava, nukage, coloured light
  fixtures, fire and flesh walls).
- Invulnerable players are drawn inverted in third person.
- Your own automap arrow is in your player or team colour in multiplayer (green in the campaign, as before).

### Changed

- Local wireless: the pause menu is still shared (the player who paused drives it), but the options in it are that
  player's own and change only on their console; the other consoles show "NAME is in the menu". Autorun and stick
  sensitivity are applied per console. Each player's options are loaded and saved on their own console in a wireless
  game too, and the control scheme can be changed there.
- Local wireless: the main menu in a session offers Multiplayer, Local Wireless (leave) and Options; New Game and
  Load Game are single-console only.
- D-pad weapon switching selects the weapon group directly.

### Fixed

- Closing the lid (or the HOME menu) no longer makes the game race afterwards to catch up.
- Player names are used everywhere: deathmatch scores, intermissions and Capture the Flag messages.
- Circle Pad and C-Stick drift: the sticks re-centre themselves at rest and use a round dead zone.
- Quitting a wireless game to the menu now ends the session; the menu no longer locks up with the lobby text behind
  it.
- Weapon switching with the D-pad no longer skips to the fist or re-selects the same weapon.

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
