"""Translation tables: PC (vanilla Doom 2 and Hexen/ZDoom) line/sector specials and thing
types -> Doom 64 (N64, DOOM64-RE p_spec.c / doominfo.c)."""
from .n64map import (MLU_CROSS, MLU_USE, MLU_SHOOT, MLU_REPEAT, MLU_RED, MLU_BLUE, MLU_YELLOW,
                     MS_DAMAGEX5, MS_DAMAGEX10, MS_DAMAGEX20, MS_SECRET, MS_SYNCSPECIALS)

W1, WR = MLU_CROSS, MLU_CROSS | MLU_REPEAT
S1, SR = MLU_USE, MLU_USE | MLU_REPEAT
G1, GR = MLU_SHOOT, MLU_SHOOT | MLU_REPEAT
DR = MLU_USE | MLU_REPEAT

# vanilla special -> (Doom 64 action, activation/key bits, note)
# Doom 64 encodes the trigger in the special word (MLU_* bits); the low 8 bits are the action.
VANILLA_LINES = {
    1: (1, DR, "door open-wait-close"), 26: (1, DR | MLU_BLUE, ""), 27: (1, DR | MLU_YELLOW, ""),
    28: (1, DR | MLU_RED, ""), 31: (31, S1, "door open stay (manual)"), 32: (31, S1 | MLU_BLUE, ""),
    33: (31, S1 | MLU_RED, ""), 34: (31, S1 | MLU_YELLOW, ""), 117: (117, DR, "blazing door"),
    118: (118, S1, "blazing door open"),
    2: (2, W1, ""), 3: (3, W1, ""), 4: (4, W1, ""), 16: (16, W1, ""),
    29: (4, S1, ""), 50: (3, S1, ""), 103: (2, S1, ""),
    42: (3, SR, ""), 61: (2, SR, ""), 63: (4, SR, ""),
    75: (3, WR, ""), 76: (16, WR, ""), 86: (2, WR, ""), 90: (4, WR, ""),
    46: (2, GR, ""),
    105: (108, WR, ""), 106: (109, WR, ""), 107: (110, WR, ""),
    108: (108, W1, ""), 109: (109, W1, ""), 110: (110, W1, ""),
    111: (108, S1, ""), 112: (109, S1, ""), 113: (110, S1, ""),
    114: (108, SR, ""), 115: (109, SR, ""), 116: (110, SR, ""),
    99: (109, SR | MLU_BLUE, ""), 133: (109, S1 | MLU_BLUE, ""), 134: (109, SR | MLU_RED, ""),
    135: (109, S1 | MLU_RED, ""), 136: (109, SR | MLU_YELLOW, ""), 137: (109, S1 | MLU_YELLOW, ""),
    # floors
    5: (5, W1, ""), 91: (5, WR, ""), 101: (5, S1, ""), 64: (5, SR, ""), 24: (5, G1, ""),
    18: (119, S1, ""), 69: (119, SR, ""), 119: (119, W1, ""), 128: (119, WR, ""),
    130: (119, W1, "turbo raise to nearest approximated (normal speed)"),
    129: (119, WR, "turbo raise approximated"), 131: (119, S1, "turbo raise approximated"),
    132: (119, SR, "turbo raise approximated"),
    19: (19, W1, ""), 83: (19, WR, ""), 102: (19, S1, ""), 45: (19, SR, ""),
    36: (36, W1, ""), 98: (36, WR, ""), 71: (36, S1, ""), 70: (36, SR, ""),
    37: (37, W1, ""), 84: (37, WR, ""),
    38: (38, W1, ""), 82: (38, WR, ""), 23: (38, S1, ""), 60: (38, SR, ""),
    30: (30, W1, ""), 96: (30, WR, ""),
    56: (56, W1, ""), 94: (56, WR, ""), 55: (56, S1, ""), 65: (56, SR, ""),
    58: (58, W1, ""), 92: (58, WR, ""), 59: (59, W1, ""), 93: (59, WR, ""),
    140: (5, S1, "raise floor 512 approximated by raise to lowest ceiling"),
    # stairs
    7: (8, S1, ""), 8: (8, W1, ""), 100: (100, W1, ""), 127: (100, S1, ""),
    # plats
    22: (22, W1, ""), 95: (22, WR, ""), 20: (22, S1, ""), 68: (22, SR, ""), 47: (22, G1, ""),
    66: (66, SR, ""), 67: (67, SR, ""), 15: (66, S1, ""), 14: (67, S1, ""),
    10: (10, W1, "lift"), 88: (10, WR, "lift"), 21: (10, S1, "lift"), 62: (10, SR, "lift"),
    121: (121, W1, ""), 120: (121, WR, ""), 122: (121, S1, ""), 123: (121, SR, ""),
    53: (53, W1, ""), 87: (53, WR, ""), 54: (54, W1, ""), 89: (54, WR, ""),
    # ceilings
    41: (43, S1, ""), 43: (43, SR, ""), 44: (44, W1, ""), 72: (44, WR, ""),
    6: (6, W1, ""), 77: (6, WR, ""), 25: (25, W1, ""), 73: (25, WR, ""), 49: (25, S1, ""),
    57: (57, W1, ""), 74: (57, WR, ""), 141: (141, W1, ""),
    # light
    17: (17, W1, ""),
    # exits
    11: (52, S1, "exit"), 52: (52, W1, "exit"), 51: (124, S1, "secret exit"), 124: (124, W1, "secret exit"),
    # teleports
    39: (39, W1, "teleport"), 97: (39, WR, "teleport"), 125: (125, W1, ""), 126: (125, WR, ""),
}

VANILLA_DROPPED = {
    9: "donut (not implemented in Doom 64)", 40: "raise ceiling to highest (no Doom 64 action)",
    12: "light change", 13: "light change", 35: "light change", 79: "light change", 80: "light change",
    81: "light change", 104: "light change", 138: "light change", 139: "light change",
}

# vanilla line specials that become line flags
VANILLA_LINE_FLAGS = {48: "scrollleft", 85: "scrollright"}

# vanilla sector special -> (doom64 special, extra sector flags, note)
VANILLA_SECTORS = {
    0: (0, 0, ""), 1: (1, 0, "flicker"), 2: (2, 0, "strobe fast"), 3: (3, 0, "strobe slow"),
    4: (2, MS_DAMAGEX20, "strobe fast + 20% damage"), 5: (0, MS_DAMAGEX10, "10% damage"),
    7: (0, MS_DAMAGEX5, "5% damage"), 8: (8, 0, "glow"), 9: (0, MS_SECRET, "secret"),
    10: (0, 0, "door close in 30s dropped"), 11: (0, MS_DAMAGEX20, "exit-damage approximated by 20% damage"),
    12: (3, MS_SYNCSPECIALS, "sync strobe slow"), 13: (2, MS_SYNCSPECIALS, "sync strobe fast"),
    14: (0, 0, "door raise in 5 min dropped"), 16: (0, MS_DAMAGEX20, "20% damage"), 17: (17, 0, "fire flicker"),
}

# ---------------------------------------------------------------- Hexen / ZDoom (BD64)
# activation (SPAC) from linedef flags bits 10..12
SPAC_CROSS, SPAC_USE, SPAC_MCROSS, SPAC_IMPACT, SPAC_PUSH, SPAC_PCROSS = range(6)
HEXEN_REPEAT = 0x200

# lock numbers (ZDoom LOCKDEFS): 1 red card, 2 blue card, 3 yellow card, 4 red skull, 5 blue skull,
# 6 yellow skull, 129-131 any-of colour
HEXEN_LOCKS = {1: MLU_RED, 2: MLU_BLUE, 3: MLU_YELLOW, 4: MLU_RED, 5: MLU_BLUE, 6: MLU_YELLOW,
               129: MLU_RED, 130: MLU_BLUE, 131: MLU_YELLOW, 132: MLU_RED, 133: MLU_BLUE, 134: MLU_YELLOW}

# ---------------------------------------------------------------- things
# Doom 2 doomednum -> Doom 64 doomednum (None = drop).  Identical numbers are listed for clarity.
THINGS = {
    # player starts / deathmatch / teleport destination (kept for the multiplayer engine)
    1: 1, 2: 2, 3: 3, 4: 4, 11: 11, 14: 14,
    # weapons
    2001: 2001, 82: 82, 2002: 2002, 2003: 2003, 2004: 2004, 2005: 2005, 2006: 2006,
    # ammo
    2007: 2007, 2048: 2048, 2008: 2008, 2049: 2049, 2010: 2010, 2046: 2046, 2047: 2047, 17: 17, 8: 8,
    # health / armor / powerups
    2011: 2011, 2012: 2012, 2013: 2013, 2014: 2014, 2015: 2015, 2018: 2018, 2019: 2019,
    2022: 2022, 2023: 2023, 2024: 2024, 2025: 2025, 2026: 2026, 2045: 2045, 83: 83,
    # keys
    5: 5, 6: 6, 13: 13, 38: 38, 39: 39, 40: 40,
    # monsters
    3004: 3004, 9: 9, 3001: 3001, 3002: 3002, 58: 58, 3005: 3005, 3003: 3003, 69: 69, 3006: 3006,
    68: 68, 67: 67, 71: 71, 16: 16,
    65: 9,       # chaingunner -> shotgun guy
    84: 3004,    # wolfenstein SS -> zombieman
    64: 3003,    # arch-vile -> baron of hell
    66: 69,      # revenant -> hell knight
    7: 16,       # spider mastermind -> cyberdemon
    # barrels / props (Doom 64 equivalents)
    2035: 1001,  # barrel
    2028: 1015,  # floor lamp -> tech lamp
    85: 1016, 86: 1016,     # tall/short tech lamps
    34: 34,      # candle
    35: 1025,    # candelabra -> red torch
    44: 1003, 55: 1003,     # blue torches
    45: 1039, 56: 1039,     # green torches -> yellow torch
    46: 1025, 57: 1025,     # red torches
    70: 1034,    # burning barrel -> red fire
    48: 1031, 30: 1031, 31: 1032, 32: 1031, 33: 1032, 36: 1032, 37: 1032,  # pillars/columns -> tech poles
    41: 1028, 42: 1029,     # evil eye / floating skull -> statues
    43: 1036, 47: 1036, 54: 1038,   # trees / stumps
    25: 1022, 26: 1022, 27: 1023, 28: 1024, 29: 1023,  # impaled bodies / skull poles
    49: 1007, 50: 1007, 51: 1047, 52: 1047, 53: 1048, 59: 1007, 60: 1047, 61: 1048, 62: 1047, 63: 1049,
    73: 1047, 74: 1048, 75: 1049, 76: 1047, 77: 1007, 78: 1049,   # hanging gore
    10: 1012, 12: 1012, 15: 1011, 18: 1011, 19: 1011, 20: 1011, 21: 1011, 22: 1011, 23: 1011,
    24: 1010, 79: 1010, 80: 1010, 81: 1010,   # dead bodies / pools
}
THINGS_DROPPED = {72: "commander keen", 88: "boss brain", 89: "boss shooter", 87: "boss target"}

# Things that block movement in Doom 64 (doominfo.c MF_SOLID) with approximate radius
SOLID_THINGS = {
    1001: 16, 1015: 16, 1016: 16, 1003: 16, 1039: 16, 1025: 16, 1050: 16, 1051: 16, 1033: 16, 1034: 16,
    1035: 16, 1028: 16, 1029: 16, 1031: 16, 1032: 16, 1036: 16, 1037: 16, 1038: 32, 1005: 16, 1024: 16,
    1022: 16, 1023: 16, 1045: 16, 2051: 16, 1006: 16, 1007: 16, 1008: 16, 1009: 16,
}

# ZDoom/Doom64TC (BD64) editor numbers that differ from Doom 64.  Most BD64 things use the
# Doom 2 numbers (actor replacements), so the vanilla table above applies first.
BD64_THINGS = {
    4827: 1038, 4838: 1037, 4829: 1036,      # NewTree01..03 -> tree / stumps
    9901: 84,                                # UnmakerSpawner -> Doom 64 laser weapon (Unmaker)
    9915: 1045,                              # BloodyStick -> bloody pole
    9921: 1028, 9922: 1029,                  # 64Gargoyle1/2 -> statues
    9925: 1025,                              # TinyRedTorch -> red torch
    9931: 1022,                              # ImpaledHead2 -> head on a stick
}
# ZDoom/GZDoom engine helper things (no visual/gameplay role on Doom 64): dropped quietly
ZDOOM_HELPERS = {
    9001: "MapSpot", 9048: "SoundEnvironment", 9080: "SkyViewpoint", 9025: "SecurityCamera/interp helper",
    3438: "VolumetricLight (BD64 effect)", 6699: "VolumetricLightningSpawn (BD64 effect)",
    19989: "BD64 effect spawner", 8741: "BD64 effect spawner",
    4001: "player 5 start", 4002: "player 6 start", 4003: "player 7 start", 4004: "player 8 start",
}
for _n in range(9800, 9900):
    ZDOOM_HELPERS.setdefault(_n, "GZDoom dynamic light")
for _n in (9321, 9322, 9923, 9924, 9917, 9929):
    ZDOOM_HELPERS.setdefault(_n, "BD64/ZDoom decoration or effect without Doom 64 art")
