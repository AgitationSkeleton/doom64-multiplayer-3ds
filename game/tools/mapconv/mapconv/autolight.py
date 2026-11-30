"""Coloured lighting for converted Doom / Doom II maps (optional: set "auto_colors", or --auto-colors).

Doom 64 lights every sector with five colours (floor, ceiling, things and walls, upper wall, lower wall; walls
shade from the upper to the lower colour on lines with ML_BLENDING). PC Doom maps only have a light level, which
the converter turns into a grey. This pass adds colour where the PC map itself shows a coloured light source, and
only where the cue is unambiguous and the same across a whole room:

  - glowing floors: lava, nukage, blood, slime and water (the converter's liquid detection) and flesh floors.
    The floor, the lower walls and the things take the colour; the ceiling and upper walls a little of it.
  - coloured light fixtures: red / amber / green / blue light flats and wall lights. The ceiling, the upper walls
    and the things take the colour; the floor and lower walls less.
  - coloured surroundings: fire, lava and blood falls, flesh and hell walls, green marble. A mild colour over the
    whole room, when such walls make up enough of it.

A room is a group of sectors joined by two-sided lines with the same light level (within 16) and the same sky or
indoor ceiling. A cue colours the whole room only if every cue in the room agrees on the colour (no red and
blue lights in one room) and covers enough of it; otherwise only the sectors with the cue itself are coloured.
White lights and plain colourful materials (carpets, bricks) are not cues: colour comes from what glows.

The cue table names Doom / Doom II IWAD textures; their colours were chosen from the IWAD art (the brightest
pixels of each texture) and pushed toward Doom 64's saturated palette. Maps with explicit colours (Hexen-format
sector colours from ACS) are left alone, as are sets that are Doom 64 maps already (BD64).
"""

# Doom 64-style light colours (multipliers on the sector's grey level, brightest channel 1.0)
RED = (1.0, 0.35, 0.3)
AMBER = (1.0, 0.72, 0.45)
FIRE = (1.0, 0.55, 0.28)
GREEN = (0.5, 1.0, 0.45)
BLUE = (0.45, 0.6, 1.0)
FLESH = (1.0, 0.55, 0.5)
MARBLE = (0.65, 0.92, 0.6)

LIQUID = {"nukage": GREEN, "lava": FIRE, "blood": RED, "water": BLUE, "sludge": AMBER}

# ceiling / wall light fixtures (flats and wall textures)
LIGHT_FLATS = {"TLITE6_5": RED, "TLITE6_6": AMBER, "GRNLITE1": GREEN, "CEIL4_3": BLUE}
LIGHT_WALLS = {"LITERED": RED, "LITEBLU1": BLUE, "LITEBLU2": BLUE, "LITEBLU3": BLUE, "LITEBLU4": BLUE,
               "COMPBLUE": BLUE, "FIREBLU1": BLUE, "FIREBLU2": BLUE}
# floors that glow besides liquids
GLOW_FLATS = {"SFLR6_1": FLESH, "SFLR6_4": FLESH, "LAVA1": FIRE, "LAVA2": FIRE, "LAVA3": FIRE, "LAVA4": FIRE,
              "RROCK05": FIRE, "RROCK06": FIRE, "RROCK07": FIRE, "RROCK08": FIRE}
# walls that colour a room
AMBIENT_WALLS = {}
for _n in ("FIRELAVA", "FIRELAV2", "FIRELAV3", "FIREMAG1", "FIREMAG2", "FIREMAG3", "FIREWALA", "FIREWALB",
           "FIREWALL"):
    AMBIENT_WALLS[_n] = FIRE
for _n in ("BFALL1", "BFALL2", "BFALL3", "BFALL4"):
    AMBIENT_WALLS[_n] = RED
for _n in ("SFALL1", "SFALL2", "SFALL3", "SFALL4"):
    AMBIENT_WALLS[_n] = GREEN
for _n in ("SKINFACE", "SKINEDGE", "SKINCUT", "SKINLOW", "SKINMET1", "SKINMET2", "SKINSCAB", "SKINSYMB",
           "SKINTEK1", "SKINTEK2", "SKSPINE1", "SKSPINE2", "SKSNAKE1", "SKSNAKE2", "SP_FACE1", "SP_FACE2",
           "SKINBORD", "SKINCUT", "SKINSYMB", "SKULWALL", "SKULWAL3", "REDWALL", "REDWALL1"):
    AMBIENT_WALLS[_n] = FLESH
for _n in ("MARBFACE", "MARBFAC2", "MARBFAC3", "MARBFAC4", "MARBLE1", "MARBLE2", "MARBLE3", "MARBLOD1",
           "GSTONE1", "GSTONE2", "GSTFONT1", "GSTFONT2", "GSTFONT3", "GSTGARG", "GSTLION", "GSTSATYR"):
    AMBIENT_WALLS[_n] = MARBLE

# strengths: how far a slot moves from grey toward the colour (0 grey .. 1 the colour itself)
FULL, HALF, MILD = 0.6, 0.3, 0.3
ROOM_LIGHT_DIFF = 16
AMBIENT_SHARE = 0.35        # of a room's wall length, for coloured surroundings
GLOW_SHARE = 0.25           # of a room's area, for a glowing floor to colour the room around it

SLOT_FLOOR, SLOT_CEIL, SLOT_THING, SLOT_UP, SLOT_LOW = range(5)


def _area(poly):
    a = 0.0
    for i in range(len(poly)):
        x1, y1 = poly[i]
        x2, y2 = poly[(i + 1) % len(poly)]
        a += x1 * y2 - x2 * y1
    return abs(a) / 2


def _len(verts, l):
    (x1, y1), (x2, y2) = verts[l.v1], verts[l.v2]
    return ((x2 - x1) ** 2 + (y2 - y1) ** 2) ** 0.5


def plan(pc, verts, lines, sides, liquids, sky_ceiling):
    """Work out the colours. Returns (per-sector list of 5 (tint, strength) or None per slot, set of sector
    indices whose walls should blend upper to lower) and a short report."""
    ns = len(pc.sectors)
    # sector areas from the bounding box of their lines (enough to weigh rooms)
    box = [[1e9, 1e9, -1e9, -1e9] for _ in range(ns)]
    wall_len = [0.0] * ns
    amb = [dict() for _ in range(ns)]          # sector -> {colour: wall length}
    lightwall = [dict() for _ in range(ns)]
    nb = [set() for _ in range(ns)]
    for l in lines:
        length = _len(verts, l)
        secs = []
        for sn in (l.side0, l.side1):
            if sn >= 0:
                secs.append(sides[sn].sector)
        for sn in (l.side0, l.side1):
            if sn < 0:
                continue
            sd = sides[sn]
            s = sd.sector
            for (x, y) in (verts[l.v1], verts[l.v2]):
                b = box[s]
                b[0], b[1], b[2], b[3] = min(b[0], x), min(b[1], y), max(b[2], x), max(b[3], y)
            wall_len[s] += length
            for t in (sd.top, sd.bottom, sd.mid):
                t = (t or "").upper()
                if t in AMBIENT_WALLS:
                    c = AMBIENT_WALLS[t]
                    amb[s][c] = amb[s].get(c, 0) + length
                if t in LIGHT_WALLS:
                    c = LIGHT_WALLS[t]
                    lightwall[s][c] = lightwall[s].get(c, 0) + length
        if len(secs) == 2 and secs[0] != secs[1]:
            nb[secs[0]].add(secs[1])
            nb[secs[1]].add(secs[0])
    area = [max(0.0, (b[2] - b[0]) * (b[3] - b[1])) if b[0] < 1e9 else 0.0 for b in box]

    # cues per sector
    glow = [None] * ns
    light = [None] * ns
    for i, s in enumerate(pc.sectors):
        c = LIQUID.get(liquids[i]) if liquids[i] else None
        c = c or GLOW_FLATS.get(s.floorpic.upper())
        glow[i] = c
        c = LIGHT_FLATS.get(s.ceilpic.upper())
        if c is None and lightwall[i]:
            c = max(lightwall[i].items(), key=lambda kv: kv[1])[0]
        light[i] = c

    # rooms
    room = [-1] * ns
    rooms = []
    for i in range(ns):
        if room[i] >= 0:
            continue
        r = len(rooms)
        stack, members = [i], []
        room[i] = r
        while stack:
            a = stack.pop()
            members.append(a)
            for b in nb[a]:
                if room[b] < 0 and abs(pc.sectors[a].light - pc.sectors[b].light) <= ROOM_LIGHT_DIFF and \
                        sky_ceiling[a] == sky_ceiling[b]:
                    room[b] = r
                    stack.append(b)
        rooms.append(members)

    out = [None] * ns
    blend = set()
    notes = {"glow": 0, "light": 0, "ambient": 0, "rooms": 0}

    def put(s, slots):
        cur = out[s] or [None] * 5
        for k, v in slots.items():
            if v is not None and (cur[k] is None or v[1] > cur[k][1]):
                cur[k] = v
        out[s] = cur

    for members in rooms:
        tot_area = sum(area[s] for s in members) or 1.0
        tot_wall = sum(wall_len[s] for s in members) or 1.0
        glows = {glow[s] for s in members if glow[s]}
        lights = {light[s] for s in members if light[s]}
        ambs = {}
        for s in members:
            for c, L in amb[s].items():
                ambs[c] = ambs.get(c, 0) + L
        coloured = False

        # glowing floors: the sector itself always; the whole room when one colour covers enough of it
        for s in members:
            if glow[s]:
                c = glow[s]
                put(s, {SLOT_FLOOR: (c, FULL), SLOT_LOW: (c, FULL), SLOT_THING: (c, FULL),
                        SLOT_CEIL: (c, HALF), SLOT_UP: (c, HALF)})
                blend.add(s)
                notes["glow"] += 1
        if len(glows) == 1:
            c = next(iter(glows))
            if sum(area[s] for s in members if glow[s]) >= GLOW_SHARE * tot_area:
                for s in members:
                    if not glow[s]:
                        put(s, {SLOT_LOW: (c, HALF), SLOT_THING: (c, HALF), SLOT_FLOOR: (c, HALF)})
                        blend.add(s)
                coloured = True

        # coloured light fixtures: one colour in the room colours all of it
        if len(lights) == 1:
            c = next(iter(lights))
            for s in members:
                strong = light[s] is not None
                put(s, {SLOT_CEIL: (c, FULL if strong else HALF), SLOT_UP: (c, FULL if strong else HALF),
                        SLOT_THING: (c, HALF), SLOT_FLOOR: (c, HALF if strong else MILD * 0.6),
                        SLOT_LOW: (c, MILD * 0.6)})
                blend.add(s)
            notes["light"] += 1
            coloured = True

        # coloured surroundings: one colour making up enough of the room's walls
        if ambs:
            c, L = max(ambs.items(), key=lambda kv: kv[1])
            others = sum(v for k, v in ambs.items() if k != c)
            if L >= AMBIENT_SHARE * tot_wall and others < 0.25 * L:
                for s in members:
                    put(s, {k: (c, MILD) for k in range(5)})
                notes["ambient"] += 1
                coloured = True
        if coloured:
            notes["rooms"] += 1
    return out, blend, notes


def mix(level, tint, strength):
    """Grey level -> (r, g, b) moved 'strength' of the way toward 'tint', keeping the brightest channel near
    the level (a coloured light is no darker than the grey it replaces)."""
    m = [1.0 - strength + strength * t for t in tint]
    top = max(m)
    return tuple(int(min(255, round(level * v / top * (1.0 + 0.1 * strength)))) for v in m)
