"""Small ACS *source* reader (the SCRIPTS lump shipped next to BEHAVIOR in BD64 maps).

Used for three things:
  * Sector_SetColor(tag, r, g, b[, desat]) calls -> per-tag sector colours (Doom 64 LIGHTS)
  * scripts run by a line (ACS_Execute) -> a Doom 64 MACRO (or a plain line special when the
    script is a single action).  delay(n) becomes a Doom 64 delay thinker (special 203) between
    macro batches; Thing_Projectile becomes a dart trap (special 202 + MT_DEST_PROJECTILE
    things, as Doom 64's own MAP09 "Even Simpler" does it).
  * "enter" scripts (run once at map start) -> sector moves baked into the map, so areas the
    script opens at start are open on Doom 64 too.

Monster-wave idioms (Thing_Spawn + `While(ThingCount(...) > 0) delay(n);`) are single-player
progression.  The BD64 sets are deathmatch-only, where nothing is spawned, so the waits are
treated as already satisfied and the spawns are dropped (logged).
"""
import re

# ACS function -> (Doom 64 action, speed-arg index or None, fast action)
FUNC = {
    "door_open": (2, 1, 109), "door_raise": (4, 1, 108), "door_close": (3, 1, 110),
    "floor_lowertolowest": (38, None, None), "floor_lowertonearest": (19, None, None),
    "floor_raisetonearest": (119, None, None), "floor_raisetohighest": (5, None, None),
    "floor_raiseandcrush": (56, None, None), "ceiling_crushstop": (57, None, None),
    "ceiling_lowertofloor": (43, None, None),
    "plat_downwaitupstay": (10, 1, 121),
    "plat_downwaitupstaylip": (10, 1, 121), "plat_perpetualraise": (53, None, None),
    "plat_perpetualraiselip": (53, None, None), "plat_stop": (54, None, None),
    "plat_upwaitdownstay": (122, None, None), "stairs_buildupdoom": (8, None, None),
}
# "by value" moves: Doom 64 macros set the global integer (special 204) and then run a custom
# floor/ceiling/plat mover.  (normal action, fast action, height-arg index, height multiplier, sign)
BYVALUE = {
    "floor_raisebyvalue": (212, 228, 2, 1, 1), "floor_lowerbyvalue": (212, 228, 2, 1, -1),
    "ceiling_raisebyvalue": (210, 226, 2, 1, 1), "ceiling_lowerbyvalue": (210, 226, 2, 1, -1),
    "plat_upbyvalue": (238, 239, 3, 8, 1), "plat_downbyvalue": (236, 237, 3, 8, 1),
}
# calls that have no gameplay effect in a Doom 64 deathmatch conversion (dropped, logged)
COSMETIC = {
    "thing_spawn", "thing_spawnfacing", "thing_spawnnofog", "spawnspot", "spawnspotfacing", "spawn",
    "radius_quake", "thing_activate", "thing_deactivate", "light_changetovalue", "light_fade",
    "light_strobe", "light_strobedoom", "light_glow", "light_flicker", "light_raisebyvalue",
    "light_lowerbyvalue", "sector_setcolor", "sector_setfade", "scroll_ceiling", "scroll_floor",
    "scroll_wall", "changecamera", "ambientsound", "localambientsound", "thingsound", "sectorsound",
    "print", "printbold", "hudmessage", "setmusic", "setfont", "thing_remove", "thing_destroy",
    "setlinetexture", "setlineblocking", "setlinespecial", "setthingspecial", "thing_changetid",
    "thing_hate", "thing_setgoal", "setactorproperty", "giveinventory", "takeinventory",
}

_script_re = re.compile(r"script\s+(\d+)\s*(\([^)]*\)|\w+)?\s*(\w+)?\s*\{", re.I)
_call_re = re.compile(r"(\w+)\s*\(([^()]*)\)\s*;")
# single-player wave gate: wait until the tagged monsters are dead
_wait_re = re.compile(r"while\s*\(\s*thingcount\s*\([^()]*\)\s*>\s*0\s*\)\s*(?:delay\s*\(\s*\d+\s*\)\s*;|;)",
                      re.I)
_stmt_re = re.compile(r"\s*(\w+)\s*\(((?:[^()]|\([^()]*\))*)\)\s*;", re.S)


def _blocks(src):
    out, kinds = {}, {}
    for m in _script_re.finditer(src):
        n = int(m.group(1))
        i = m.end()
        depth = 1
        j = i
        while j < len(src) and depth:
            if src[j] == "{":
                depth += 1
            elif src[j] == "}":
                depth -= 1
            j += 1
        out[n] = src[i:j - 1]
        kinds[n] = " ".join(x for x in (m.group(2), m.group(3)) if x and not x.startswith("(")).lower()
    return out, kinds


def _ints(args):
    res = []
    for a in args.split(","):
        a = a.strip()
        if not a:
            continue
        try:
            res.append(int(a, 0))
        except ValueError:
            return None
    return res


class ACSInfo:
    def __init__(self, src):
        src = re.sub(r"//[^\n]*", "", src)
        src = re.sub(r"/\*.*?\*/", "", src, flags=re.S)
        self.blocks, self.kinds = _blocks(src)
        self.sector_colors = {}
        for body in self.blocks.values():
            for fn, args in _call_re.findall(body):
                if fn.lower() == "sector_setcolor":
                    v = _ints(args)
                    if v and len(v) >= 4:
                        self.sector_colors[v[0]] = (max(0, min(255, v[1])), max(0, min(255, v[2])),
                                                    max(0, min(255, v[3])))

    def enter_scripts(self):
        return sorted(n for n, k in self.kinds.items() if "enter" in k.split())

    def steps(self, n, keep=()):
        """Parse script n into a flat statement list: [("call", fn, [ints]) | ("delay", tics)].
        Returns (steps, dropped_notes) or (None, why) when the script has real control flow."""
        body = self.blocks.get(n)
        if body is None:
            return None, "script %d not found" % n
        notes = []
        if _wait_re.search(body):
            notes.append("monster-wave wait (ThingCount) treated as satisfied")
            body = _wait_re.sub("", body)
        if re.search(r"\b(while|if|for|until|do|switch|tagwait|polywait|scriptwait|random|restart)\b", body, re.I):
            return None, "control flow"
        out = []
        pos = 0
        for m in _stmt_re.finditer(body):
            if body[pos:m.start()].strip():
                return None, "unparsed statement %r" % body[pos:m.start()].strip()[:40]
            pos = m.end()
            fn = m.group(1).lower()
            if fn == "delay":
                v = _ints(m.group(2))
                if not v:
                    return None, "non-constant delay"
                out.append(("delay", v[0]))
                continue
            v = _ints(m.group(2))
            if (fn in COSMETIC and fn not in keep) or v is None:
                if fn != "sector_setcolor":          # colours are applied from the enter scripts
                    notes.append("%s dropped" % m.group(1))
                continue
            out.append(("call", fn, v))
        if body[pos:].strip():
            return None, "unparsed statement %r" % body[pos:].strip()[:40]
        return out, notes

    def script_macro(self, n, dart=None):
        """Translate script n into Doom 64 macro entries.

        dart(pairs) -> tid: called with [(spot_tid, byte_angle), ...] for each group of
        Thing_Projectile calls; returns the tid of the Doom 64 dart projectors made for them.
        Returns (entries, notes) with entries = [(batch_id, tag, special), ...] (no terminator),
        or (None, why)."""
        st, notes = self.steps(n)
        if st is None:
            return None, notes
        notes = list(notes)
        entries = []
        bid = 10
        darts = []

        def flush_darts():
            if darts:
                if dart is None:
                    return False
                entries.append((bid, dart(list(darts)), 202))
                del darts[:]
            return True

        for s in st:
            if s[0] == "delay":
                if not flush_darts():
                    return None, "Thing_Projectile without dart support"
                if entries and entries[-1][0] == bid:
                    entries.append((bid, max(1, s[1]), 203))
                    bid += 10
                continue
            _, fn, v = s
            if fn == "thing_projectile":
                if len(v) < 3:
                    return None, "bad Thing_Projectile"
                if v[1] != 51:
                    notes.append("Thing_Projectile type %d fired as a Doom 64 dart" % v[1])
                darts.append((v[0], v[2] & 255))
                continue
            if not flush_darts():
                return None, "Thing_Projectile without dart support"
            if fn in BYVALUE:
                act, fast, hi, mul, sign = BYVALUE[fn]
                if len(v) <= hi:
                    return None, "bad %s" % fn
                h = sign * v[hi] * mul
                if fn == "plat_downbyvalue":
                    h = v[hi] * mul
                entries.append((bid, h, 204))
                entries.append((bid, v[0], fast if len(v) > 1 and v[1] >= 64 else act))
                continue
            f = FUNC.get(fn)
            if f is None or not v:
                return None, "no Doom 64 equivalent for %s" % fn
            act, si, fastact = f
            if si is not None and len(v) > si and v[si] >= 64 and fastact:
                act = fastact
            entries.append((bid, v[0], act))
        if not flush_darts():
            return None, "Thing_Projectile without dart support"
        # a trailing delay has nothing to wait for
        while entries and entries[-1][2] == 203:
            entries.pop()
        if not entries:
            return None, "no convertible actions"
        return entries, notes


def parse(src):
    return ACSInfo(src)
