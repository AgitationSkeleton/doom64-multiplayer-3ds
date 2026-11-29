"""Where can a Doom 64 deathmatch player get to?  A directed reachability graph per map.

Nodes are the cells of an 8-unit grid where the player box fits (clearance.ClearanceChecker,
the engine's PM_CheckPosition rules).  Edges:

  * walking to a neighbour cell: the step up is at most 24 and the shared opening at least the
    player height; stepping down any height is allowed (drops are one-way);
  * doors are open (ceiling = lowest surrounding ceiling - 4, as EV_DoDoor).  All keys are given
    in deathmatch, so locked doors count as openable;
  * lifts and other floor movers: the floor can be anywhere between the lowest and the highest
    neighbouring floor, so a lift connects its bottom and top;
  * teleport lines (special 39, also inside macros): from the cells touching the line on its
    front side to the cell of the destination (thing 14 whose tid is the line tag), one-way.

Switch- or trigger-opened bars and doors are treated as open, which is what a deathmatch with
"DM Trigger Fixes" gives.  With strict=True only manual (use) doors, lifts with a use or walk
trigger next to them and teleports count, and remotely triggered movers keep their map heights:
the conservative graph for spots that must work even with that option off.

The main arena is the largest strongly connected component (from any cell to any other and
back).  `main_component()` returns its cell set; `cell_of(x, y)` maps a point to a cell.

Hull: radius 15 (19 - 4) on the 8-unit grid, so a cell centre within 4 units of a spot the real
hull fits is never missed; a passage 30-37 units wide can therefore pass as open here
(clearance.check reports those separately with the exact hull).
"""
import sys

from . import n64map as N
from .clearance import ClearanceChecker, _Hull, moving_sectors, _neighbours, GRID, MAXSTEP, D64_HEIGHT

REACH_HULL = _Hull(15, D64_HEIGHT, 70)
TELEPORT = 39
DOOR_ACTIONS = {1, 2, 3, 4, 16, 26, 27, 28, 31, 32, 33, 34, 108, 109, 110, 117, 118}
MANUAL = {1, 26, 27, 28, 31, 32, 33, 34, 117, 118}


def _line_actions(m):
    """[(action, tag, line_index or None)] for every line special, including macro contents."""
    out = []
    for li, l in enumerate(m.lines):
        sp = l.special & 0x1FF
        if not sp:
            continue
        if sp >= 256:
            k = sp - 256
            if k < len(m.macros):
                for e in m.macros[k][:-1]:
                    out.append((e[2] & 0xFF, e[1], li))
            continue
        out.append((sp & 0xFF, l.tag, li))
    return out


class Reach:
    def __init__(self, m, strict=False, hull=REACH_HULL):
        self.m = m
        self.hull = hull
        c = self.c = ClearanceChecker(m)
        nb = _neighbours(m)
        acts = _line_actions(m)
        tagged = {}
        for i, s in enumerate(m.sectors):
            if s.tag:
                tagged.setdefault(s.tag, []).append(i)
        doors, movers = set(), set()
        for act, tag, li in acts:
            l = m.lines[li]
            if act in MANUAL and l.side1 >= 0 and not tag:
                doors.add(m.sides[l.side1].sector)
                continue
            if strict and not (l.special & 0x4000):
                continue          # walk-over / shoot triggers may be one-way sealing traps
            for t in tagged.get(tag, ()):
                (doors if act in DOOR_ACTIONS else movers).add(t)
        # reset ClearanceChecker's door model, then apply ours
        c.ceil = [s.ceilh for s in m.sectors]
        c.floor = [s.floorh for s in m.sectors]
        c.fhi = list(c.floor)
        for si in doors | movers:
            ns = nb.get(si, ())
            if not ns:
                continue
            c.ceil[si] = max(c.ceil[si], min(m.sectors[o].ceilh for _, o in ns) - 4)
            if si in movers:
                c.floor[si] = min(c.floor[si], min(m.sectors[o].floorh for _, o in ns))
                c.fhi[si] = max(c.fhi[si], max(m.sectors[o].floorh for _, o in ns))
        self.doors, self.movers = doors, movers
        self.fit, self.region = c.fill(hull)
        self._edges()
        self._scc()

    # ---- graph
    def cell_of(self, x, y, maxd=12):
        """Fitting cell for map point (x, y): its own, else the nearest within maxd units."""
        cx, cy = int(x // GRID), int(y // GRID)
        if (cx, cy) in self.fit:
            return (cx, cy)
        best = None
        r = maxd // GRID + 1
        for dx in range(-r, r + 1):
            for dy in range(-r, r + 1):
                k = (cx + dx, cy + dy)
                if k in self.fit:
                    d = (k[0] * GRID + GRID / 2 - x) ** 2 + (k[1] * GRID + GRID / 2 - y) ** 2
                    if d <= maxd * maxd and (best is None or d < best[0]):
                        best = (d, k)
        return best[1] if best else None

    def _edges(self):
        fit, H = self.fit, self.hull.height
        adj = {k: [] for k in fit}
        for (cx, cy), (fa, ca, ha) in fit.items():
            for dx in (-1, 0, 1):
                for dy in (-1, 0, 1):
                    if not dx and not dy:
                        continue
                    n = (cx + dx, cy + dy)
                    r = fit.get(n)
                    if r is None:
                        continue
                    fb, cb, hb = r
                    # step up: the lowest the target floor can be vs the highest ours can be
                    if fb - ha > MAXSTEP:
                        continue
                    if min(ca, cb) - max(fa, fb) < H:
                        continue
                    adj[(cx, cy)].append(n)
        # teleports
        m = self.m
        dest = {}
        for t in m.things:
            if t.type == 14 and t.tid:
                k = self.cell_of(t.x, t.y, 24)
                if k is not None:
                    dest.setdefault(t.tid, []).append(k)
        self.teleports = 0
        for act, tag, li in _line_actions(m):
            if act != TELEPORT or tag not in dest:
                continue
            l = m.lines[li]
            X1, Y1 = m.vx[l.v1] / 65536.0, m.vy[l.v1] / 65536.0
            X2, Y2 = m.vx[l.v2] / 65536.0, m.vy[l.v2] / 65536.0
            dx, dy = X2 - X1, Y2 - Y1
            L = max(1.0, (dx * dx + dy * dy) ** 0.5)
            steps = int(L // 4) + 1
            src = set()
            for i in range(steps + 1):
                px, py = X1 + dx * i / steps, Y1 + dy * i / steps
                # a little in front of the line (right-hand side)
                fx, fy = px + dy / L * 12, py - dx / L * 12
                k = self.cell_of(fx, fy, 12)
                if k is not None:
                    src.add(k)
            for s_ in src:
                for d in dest[tag]:
                    adj[s_].append(d)
                    self.teleports += 1
        self.adj = adj

    def _scc(self):
        """Tarjan, iterative.  self.comp[cell] = component id; self.main = largest component's id."""
        adj = self.adj
        index, low, onst, comp = {}, {}, set(), {}
        stack, idx, ncomp = [], 0, 0
        sys.setrecursionlimit(10000)
        for root in adj:
            if root in index:
                continue
            work = [(root, 0)]
            while work:
                v, pi = work[-1]
                if pi == 0:
                    index[v] = low[v] = idx
                    idx += 1
                    stack.append(v)
                    onst.add(v)
                recurse = False
                nbrs = adj[v]
                for i in range(pi, len(nbrs)):
                    w = nbrs[i]
                    if w not in index:
                        work[-1] = (v, i + 1)
                        work.append((w, 0))
                        recurse = True
                        break
                    elif w in onst:
                        low[v] = min(low[v], index[w])
                if recurse:
                    continue
                work.pop()
                if work:
                    u = work[-1][0]
                    low[u] = min(low[u], low[v])
                if low[v] == index[v]:
                    while True:
                        w = stack.pop()
                        onst.discard(w)
                        comp[w] = ncomp
                        if w == v:
                            break
                    ncomp += 1
        self.comp = comp
        size = {}
        for v, k in comp.items():
            size[k] = size.get(k, 0) + 1
        self.size = size
        self.main = max(size, key=lambda k: (size[k], -k)) if size else None

    def in_main(self, x, y):
        k = self.cell_of(x, y)
        return k is not None and self.comp.get(k) == self.main

    def main_cells(self):
        return {k for k, c in self.comp.items() if c == self.main}


def bad_dm_starts(m, reach=None):
    """[(thing, reason)] for deathmatch starts outside the main strongly connected area."""
    r = reach or Reach(m)
    out = []
    for t in m.things:
        if t.type != 11:
            continue
        k = r.cell_of(t.x, t.y)
        if k is None:
            out.append((t, "player box does not fit"))
        elif r.comp.get(k) != r.main:
            out.append((t, "outside the main area (component of %d cells; main %d)" % (
                r.size[r.comp[k]], r.size[r.main])))
    return out
