"""Doom 64 (N64, DOOM64-RE) engine limits that a converted map must respect, and checks.

Sources (DOOM64-RE unless noted):
  r_local.h   MAXSUBSECTORS 256  visible subsectors per frame (extra are silently not drawn)
  r_local.h   MAXVISSPRITES 256  sprites per frame
  r_phase3.c  R_RenderPlane clamps a leaf to 32 vertices (N64 vertex cache)
  p_setup.c   seg length stored as (short)(len*16)      -> seg length < 2048 units
  p_setup.c   node partition / bbox are int16, children uint16 with 0x8000 flag
  p_setup.c   blockmap offsets are int16 words           -> lump <= 32767 words
  p_setup.c   P_LoadThings: doomednum < 4096 (I_Error); P_SpawnMapThing: unknown type -> I_Error
  p_setup.c   P_SetupLevel: I_Error if < 64 KB zone left after loading
  mem_heap.c  zone heap 0x26B510 bytes (~2.42 MB) shared with textures/sprites/sounds cache
  p_spec.h    MAXCEILINGS 30, MAXPLATS 30 active at once (overflow is I_Error), MAXBUTTONS 16
  p_spec.c    heightlist[20] in P_FindNextHighestFloor has no bounds check
  p_macros.c  one macro runs at a time; line special >= 256 must be < 256 + nummacros
  r_phase3.c  vertex positions go to N64 Vtx as int16 -> |coord| <= 32767
"""
import math

from . import n64map as N

MAXSUBSECTORS = 256
# visibility_estimate() ignores height occlusion, so it over-counts; on the 32 original maps
# it peaks at 297 (MAP31), which renders fine on hardware.  Converted maps are only flagged
# (and auto-fixed) when they exceed what the originals already do.
VIS_SUBSECTOR_BUDGET = 300
MAXVISSPRITES = 256
MAXLEAFVERTS = 32
MAX_SEG_LENGTH = 2000          # < 2048 with margin
MAX_COORD = 32767
MAX_BLOCKMAP_WORDS = 32767
MAX_DOOMEDNUM = 4095
MAXCEILINGS = 30
MAXPLATS = 30
HEIGHTLIST = 20
ZONE_HEAP = 0x26B510
MIN_FREE = 0x10000

# Measured on the 32 original maps with the same estimators (see validate.calibrate)
ORIGINAL_MAX_RAW = 257344          # MAP31 uncompressed map WAD
ORIGINAL_MAX_COMPRESSED = 119788   # MAP31 compressed


PLAT_ACTIONS = {10, 22, 53, 66, 67, 121, 122, 123, 236, 237, 238, 239}
CEIL_ACTIONS = {6, 25, 43, 44, 141, 210, 226, 227, 232, 245, 252}
NEXTHIGHEST_ACTIONS = {119, 22}


def check(m, known_types=None, vis=None):
    """Return list of (severity, code, message).  severity: 'error' | 'warn' | 'info'."""
    out = []
    xs = [x / 65536.0 for x in m.vx]
    ys = [y / 65536.0 for y in m.vy]
    if xs and (max(map(abs, xs)) > MAX_COORD or max(map(abs, ys)) > MAX_COORD):
        out.append(("error", "coords", "vertex outside int16 range"))
    for i, s in enumerate(m.segs):
        x1, y1, x2, y2 = xs[s.v1], ys[s.v1], xs[s.v2], ys[s.v2]
        if math.hypot(x2 - x1, y2 - y1) * 16 > 32767:
            out.append(("error", "seglen", "seg %d longer than 2047 units" % i))
            break
    big = [len(l) for l in m.leafs if len(l) > MAXLEAFVERTS]
    if big:
        out.append(("warn", "leafverts", "%d leaf(s) over %d vertices (floor clipped)" % (len(big), MAXLEAFVERTS)))
    if len(m.blockmap) > MAX_BLOCKMAP_WORDS:
        out.append(("error", "blockmap", "blockmap %d words > 32767 (int16 offsets)" % len(m.blockmap)))
    for name, n in (("segs", len(m.segs)), ("subsectors", len(m.ssectors)), ("nodes", len(m.nodes)),
                    ("lines", len(m.lines)), ("sides", len(m.sides)), ("sectors", len(m.sectors)),
                    ("vertexes", len(m.vx))):
        if n > 32767:
            out.append(("error", "count", "%s count %d > 32767" % (name, n)))
    unknown = {}
    for t in m.things:
        if t.type > MAX_DOOMEDNUM:
            out.append(("error", "thingtype", "thing type %d >= 4096" % t.type))
        if known_types is not None and t.type not in known_types:
            unknown[t.type] = unknown.get(t.type, 0) + 1
    mp = {k: v for k, v in unknown.items() if k in (2, 3, 4, 11)}
    if mp:
        out.append(("info", "mpstarts", "multiplayer starts %s: not in stock RE mobjinfo; the MP engine must "
                    "consume types 2-4/11 before P_SpawnMapThing" % ", ".join("%dx%d" % (v, k) for k, v in sorted(mp.items()))))
    for k, v in sorted(unknown.items()):
        if k not in (2, 3, 4, 11):
            out.append(("warn", "thingtype", "%d thing(s) of type %d not in Doom 64 mobjinfo" % (v, k)))
    # plats / ceilings per trigger
    tags = {}
    for i, s in enumerate(m.sectors):
        tags.setdefault(s.tag, []).append(i)
    plats_total = 0
    for l in m.lines:
        act = l.special & 0xFF
        if l.special & N.MLU_MACRO:
            continue
        nsec = len(tags.get(l.tag, [])) if l.tag else 1
        if act in PLAT_ACTIONS and nsec > MAXPLATS:
            out.append(("error", "plats", "line special %d moves %d plats (> %d)" % (act, nsec, MAXPLATS)))
        if act in CEIL_ACTIONS and nsec > MAXCEILINGS:
            out.append(("error", "ceilings", "line special %d moves %d ceilings (> %d)" % (act, nsec, MAXCEILINGS)))
        if act == 53:
            plats_total += nsec
    if plats_total > MAXPLATS:
        out.append(("warn", "plats", "%d perpetual plats in map (> %d active slots)" % (plats_total, MAXPLATS)))
    # heightlist overflow risk
    nb = neighbours(m)
    for l in m.lines:
        act = l.special & 0xFF
        if act in NEXTHIGHEST_ACTIONS and l.tag:
            for si in tags.get(l.tag, []):
                if nb[si] > HEIGHTLIST:
                    out.append(("warn", "heightlist", "sector %d has %d neighbour lines; special %d may overflow "
                                "heightlist[20]" % (si, nb[si], act)))
    for l in m.lines:
        sp = l.special & 0x1FF
        if sp >= 256 and sp - 256 >= len(m.macros):
            out.append(("error", "macro", "line references missing macro %d" % (sp - 256)))
    est, raw = m.memory_estimate()
    if raw > ORIGINAL_MAX_RAW:
        out.append(("warn", "size", "map data %d bytes > largest original map (%d)" % (raw, ORIGINAL_MAX_RAW)))
    if vis is not None:
        if vis["max_subsectors"] > VIS_SUBSECTOR_BUDGET:
            out.append(("warn", "vissubsectors", "estimated %d visible subsectors from one spot (worst original "
                        "map ~%d; engine cap %d): distant floors/walls may drop out" % (
                            vis["max_subsectors"], VIS_SUBSECTOR_BUDGET, MAXSUBSECTORS)))
        if vis["max_sprites"] > MAXVISSPRITES:
            out.append(("warn", "vissprites", "estimated %d visible things (> %d)" % (vis["max_sprites"], MAXVISSPRITES)))
    return out


def neighbours(m):
    cnt = [0] * len(m.sectors)
    for l in m.lines:
        if l.side0 >= 0 and l.side1 >= 0:
            a = m.sides[l.side0].sector
            b = m.sides[l.side1].sector
            if a != b:
                cnt[a] += 1
                cnt[b] += 1
    return cnt


def visibility_estimate(m, samples=96, fov_deg=90):
    """Crude potential-visibility estimate: from sample points (subsector centroids) count the
    subsectors / things whose centre is reachable by a straight line that crosses no
    one-sided wall and no closed (zero-height) opening, inside the worst 90-degree view
    wedge (Doom 64's horizontal FOV).  Height/ledge occlusion is ignored, so this is an
    upper bound of what R_RenderBSPNode would queue (MAXSUBSECTORS) from that spot."""
    from .geom import leaf_polygon, polygon_centroid
    xs = [x / 65536.0 for x in m.vx]
    ys = [y / 65536.0 for y in m.vy]
    blockers = []
    for l in m.lines:
        if l.side1 < 0 or l.side0 < 0:
            blockers.append(l)
            continue
        f = m.sectors[m.sides[l.side0].sector]
        b = m.sectors[m.sides[l.side1].sector]
        if min(f.ceilh, b.ceilh) <= max(f.floorh, b.floorh):
            blockers.append(l)
    # grid acceleration
    G = 256.0
    grid = {}
    segs = []
    for l in blockers:
        x1, y1, x2, y2 = xs[l.v1], ys[l.v1], xs[l.v2], ys[l.v2]
        k = len(segs)
        segs.append((x1, y1, x2, y2))
        for gx in range(int(min(x1, x2) // G), int(max(x1, x2) // G) + 1):
            for gy in range(int(min(y1, y2) // G), int(max(y1, y2) // G) + 1):
                grid.setdefault((gx, gy), []).append(k)
    cents = []
    for i in range(len(m.leafs)):
        p = leaf_polygon(m, i)
        cents.append(polygon_centroid(p) if len(p) >= 3 else (0, 0))

    def visible(ax, ay, bx, by):
        dx, dy = bx - ax, by - ay
        steps = int(max(abs(dx), abs(dy)) // (G / 2)) + 1
        seen = set()
        for s in range(steps + 1):
            px = ax + dx * s / steps
            py = ay + dy * s / steps
            for k in grid.get((int(px // G), int(py // G)), ()):
                if k in seen:
                    continue
                seen.add(k)
                x1, y1, x2, y2 = segs[k]
                d1 = (x2 - x1) * (ay - y1) - (y2 - y1) * (ax - x1)
                d2 = (x2 - x1) * (by - y1) - (y2 - y1) * (bx - x1)
                if (d1 > 0) == (d2 > 0):
                    continue
                d3 = (bx - ax) * (y1 - ay) - (by - ay) * (x1 - ax)
                d4 = (bx - ax) * (y2 - ay) - (by - ay) * (x2 - ax)
                if (d3 > 0) != (d4 > 0):
                    return False
        return True

    n = len(cents)
    step = max(1, n // samples)
    best_ss = best_th = best_all = 0
    worst = None
    fov = math.radians(fov_deg)

    def wedge(angles):
        if not angles:
            return 0
        a = sorted(angles)
        a2 = a + [x + 2 * math.pi for x in a]
        best = j = 0
        for i in range(len(a)):
            while j < len(a2) and a2[j] - a[i] <= fov:
                j += 1
            best = max(best, j - i)
        return best

    for i in range(0, n, step):
        ax, ay = cents[i]
        angs = []
        for j in range(n):
            if j != i and visible(ax, ay, cents[j][0], cents[j][1]):
                angs.append(math.atan2(cents[j][1] - ay, cents[j][0] - ax))
        tang = [math.atan2(th.y - ay, th.x - ax) for th in m.things if visible(ax, ay, th.x, th.y)]
        c = wedge(angs) + 1
        best_all = max(best_all, len(angs) + 1)
        if c > best_ss:
            best_ss = c
            worst = (round(ax), round(ay))
        best_th = max(best_th, wedge(tang))
    return {"max_subsectors": best_ss, "max_sprites": best_th, "worst_spot": worst, "fov": fov_deg,
            "max_subsectors_all_directions": best_all, "samples": len(range(0, n, step))}
