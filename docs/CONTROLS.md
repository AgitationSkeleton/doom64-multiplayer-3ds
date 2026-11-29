# 3DS controls

The control schemes are the same as [PsyDoom 3DS](https://github.com/AgitationSkeleton/PsyDoom_3DS)'s, so both
ports play alike. Pick one in **Options > Controls > Scheme**; the default follows the model (Modern on a New 3DS,
PSX on an Old 3DS or 2DS). The same screen has **Autorun**.

Implementation: `platform/ctr/c_input.c` (buttons and sticks) and `platform/ctr/c_bottom.c` (touch screen). Every
input becomes the N64 pad word the game already reads, for Doom 64's controller layout *Default 1*, which the 3DS
build keeps fixed. Nothing else reaches the game, so all of it is local input and safe for local wireless play.

## Modern (default on New 3DS)

| 3DS | Action |
|---|---|
| Circle Pad | move and strafe (while the C-Stick turns, strafing is digital: the N64 pad has one analog X) |
| C-Stick left/right | turn |
| D-pad up | Super Shotgun / Shotgun |
| D-pad down | Rocket Launcher / Chainsaw |
| D-pad right | Chaingun / Pistol |
| D-pad left | Unmaker / BFG / Plasma Gun (strongest owned first) |
| ZL / ZR | previous / next weapon |
| A, B, L | use |
| X, R | attack (and respawn) |
| Y | run |
| START | pause menu |
| SELECT | touch-screen map style (lines / textured) |

## PSX (default on Old 3DS and 2DS) and PSX Alt

| 3DS | PSX | PSX Alt |
|---|---|---|
| D-pad up/down | move forward / back | same |
| D-pad left/right | turn | same |
| L / R | strafe left / right | same |
| Circle Pad up / down / right / left | weapon groups as Modern's D-pad up / down / right / left | same |
| C-Stick left/right (New 3DS) | turn | same |
| ZL / ZR | previous / next weapon | same |
| A | use | strafe modifier |
| B | strafe modifier (D-pad left/right strafes) | use |
| X | attack (and respawn) | same |
| Y | run | same |
| START | pause menu | same |
| SELECT | touch-screen map style | same |

A weapon group picks its first weapon, or the second when the first is already in hand or not owned.

## Menus

The menus are on the touch screen: tap a row, or use the D-pad / Circle Pad and A (X, Y and R also confirm).
B, SELECT and START go back. While a game is paused, the touch screen shows the pause menu and, in multiplayer, the
top screen shows the scores.

## Touch screen in play

The touch screen shows the automap, following you. Drag it to look around; it snaps back once you walk 48 units
away from where you pulled it. SELECT switches between the line map and the textured map. The square in the top
right corner is the local wireless link (green good, yellow fair, red poor, blinking while searching), as in
PsyDoom 3DS.

## Feel

- Dead zone: 12.5% of the stick throw on both sticks, as PsyDoom 3DS's default.
- Turning speed and acceleration are Doom 64's own; the analog turn rate follows Options > Sensitivity.
