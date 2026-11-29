"""Precomputed multiplayer things for the original maps (MAP01-MAP32).

Placing co-op/deathmatch starts and deathmatch-only items on the original Doom 64 maps runs a reachability
analysis per map, several minutes in all. The result only depends on the original WAD, and the patcher accepts
exactly one ROM (checked by MD5), so it is computed once here and shipped as a small JSON file: for each map, the
things that are added and the few existing ones that are moved. It holds thing positions, types and flags only,
no map geometry or other game data.

    make(original_wad) -> dict          compute (slow), the same work api.build_wad does
    apply(m, entry) -> bool             put one map's changes on an N64Map; False if the map does not match
"""
import hashlib

from .n64map import N64Map, Thing
from .wad import Wad

FIELDS = ("x", "y", "z", "angle", "type", "options", "tid")
VERSION = 1


def _rec(t):
    return [getattr(t, f) for f in FIELDS]


def _things_hash(m):
    h = hashlib.sha1()
    for t in m.things:
        h.update((",".join(str(v) for v in _rec(t)) + ";").encode())
    return h.hexdigest()


def map_changes(before, after):
    """The changes that turn map 'before' into 'after' (things only)."""
    a, b = [_rec(t) for t in before.things], [_rec(t) for t in after.things]
    if len(b) < len(a):
        raise ValueError("things were removed; origthings only records moves and additions")
    return {
        "things": len(a),
        "hash": _things_hash(before),
        "set": {str(i): b[i] for i in range(len(a)) if a[i] != b[i]},
        "add": b[len(a):],
    }


def make(original_wad, log=print, dm_items=True):
    """Compute every original map's changes, exactly as api.build_wad does without precomputed data."""
    from .d64data import D64Data
    from .starts import place_starts
    from .spawncheck import fix_starts
    d64 = D64Data(original_wad)
    wad = Wad.load(original_wad, n64=True)
    out = {"version": VERSION, "maps": {}}
    for i in range(1, 33):
        nm = "MAP%02d" % i
        idx = wad.index(nm)
        if idx < 0:
            continue
        before = N64Map.from_lump(wad.lumps[idx], nm)
        m = N64Map.from_lump(wad.lumps[idx], nm)
        place_starts(m, d64=d64, mapname=nm)
        fix_starts(m, nm)
        if dm_items:
            from .dmitems import add_dm_items
            add_dm_items(m, i)
        out["maps"][nm] = map_changes(before, m)
        log("%s: %d moved, %d added" % (nm, len(out["maps"][nm]["set"]), len(out["maps"][nm]["add"])))
    return out


def apply(m, entry):
    """Apply one map's changes to N64Map m. Returns False (and changes nothing) if m is not the map they were
    made for."""
    if len(m.things) != entry["things"] or _things_hash(m) != entry["hash"]:
        return False
    for i, rec in entry["set"].items():
        t = m.things[int(i)]
        for f, v in zip(FIELDS, rec):
            setattr(t, f, v)
    for rec in entry["add"]:
        m.things.append(Thing(*rec))
    return True
