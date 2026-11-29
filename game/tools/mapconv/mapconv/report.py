"""Summary report (Markdown) over converted sets and the original-map calibration."""
import glob
import json
import os


def write_summary(outdir):
    sets = []
    for p in sorted(glob.glob(os.path.join(outdir, "*", "*.json"))):
        try:
            d = json.load(open(p))
        except Exception:
            continue
        if isinstance(d, dict) and "maps" in d and "set" in d:
            sets.append(d)
    L = ["# mapconv summary", ""]
    cal = os.path.join(outdir, "originals.json")
    if os.path.exists(cal):
        c = json.load(open(cal))
        L += ["## Original DOOM64.WAD maps (parser round-trip + calibration)", "",
              "| map | raw | lump | lines | ss | max leaf | vis ss | vis things | zone est | issues |",
              "|---|---|---|---|---|---|---|---|---|---|"]
        for e in c["maps"]:
            L.append("| %s | %d | %d | %d | %d | %d | %s | %s | %d | %s |" % (
                e["map"], e["raw"], e["compressed"], e["stats"]["lines"], e["stats"]["subsectors"],
                e["stats"]["max_leaf_verts"], e["vis"][0] if e["vis"] else "-", e["vis"][1] if e["vis"] else "-",
                e["zone_estimate"], "; ".join(e["errors"] + e["warnings"]) or "ok"))
        L.append("")
        L.append("Round trip: every original map lump decodes, parses and re-serialises to identical lump "
                 "bytes: **%s**." % ("yes" if c.get("roundtrip_ok") else "NO"))
        L.append("")
    for s in sets:
        L += ["## %s (%s), MAP%02d-MAP%02d" % (s["episode"], s["source"], s["first_map"], s["last_map"]), "",
              s.get("credit", ""), "",
              "| lump | source | name | music | sky | next | lump B | raw B | lines | sectors | ss | max leaf | vis ss/things | errors | fixes |",
              "|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|"]
        for e in s["maps"]:
            st = e["stats"]
            vi = e.get("visibility") or {}
            L.append("| %s | %s | %s | %d | %d %s | %d | %d | %d | %d | %d | %d | %d | %s/%s | %d | %s |" % (
                e["lump"], e["source_map"], e["name"], e["music"], e["sky"], e["sky_flat"], e["next"],
                e["size"]["compressed"], e["size"]["raw"], st["lines"], st["sectors"], st["subsectors"],
                st["max_leaf_verts"], vi.get("max_subsectors", "-"), vi.get("max_sprites", "-"),
                len(e["errors"]), "; ".join(e["fixes"]) or "-"))
        L.append("")
        for e in s["maps"]:
            extra = []
            if e["dropped_things"]:
                extra.append("dropped things: " + ", ".join("%s x%d (%s)" % (k, v["count"], v["why"])
                                                            for k, v in e["dropped_things"].items()))
            if e["dropped_specials"]:
                extra.append("dropped specials: " + ", ".join("%s x%d (%s)" % (k, v["count"], v["why"])
                                                              for k, v in e["dropped_specials"].items()))
            if e["approximated_specials"]:
                extra.append("approximated: " + ", ".join("%s x%d (%s)" % (k, v["count"], v["why"])
                                                          for k, v in e["approximated_specials"].items()))
            if e["textures_guessed"]:
                extra.append("textures not in the curated tables: " + ", ".join(
                    "%s->%s" % kv for kv in sorted(e["textures_guessed"].items())))
            if e["warnings"]:
                extra.append("warnings: " + "; ".join(e["warnings"]))
            if e.get("starts") and e["starts"].get("added"):
                extra.append("starts added: " + ", ".join("%d@(%d,%d)" % (a["type"], a["x"], a["y"])
                                                          for a in e["starts"]["added"]))
            if extra:
                L.append("**%s %s**" % (e["lump"], e["name"]))
                L += ["- " + x for x in extra]
                L.append("")
    from .spawncheck import describe
    st = os.path.join(outdir, "original_starts.json")
    if os.path.exists(st):
        d = json.load(open(st))
        L += ["## Multiplayer starts added to the original maps", "",
              "| map | existing | coop added | DM added | notes |", "|---|---|---|---|---|"]
        for k, v in d.items():
            co = sum(1 for a in v["added"] if a["type"] in (2, 3, 4))
            dm = sum(1 for a in v["added"] if a["type"] == 11)
            notes = v["notes"] + ["start " + describe(f) for f in v.get("fixed", [])]
            L.append("| %s | %s | %d | %d | %s |" % (k, v["existing"], co, dm, "; ".join(notes) or "-"))
        L.append("")
    p = os.path.join(outdir, "REPORT.md")
    with open(p, "w", encoding="utf-8") as f:
        f.write("\n".join(L) + "\n")
    return p


def calibrate_originals(d64, outdir, vis=True):
    """Parse + round-trip + validate the original maps; writes outdir/originals.json."""
    from .n64map import N64Map
    from .wad import Wad
    from .validate import validate
    from . import limits, d64codec
    res = {"maps": [], "roundtrip_ok": True}
    for nm in d64.maps:
        l = d64.wad.get(nm)
        raw = d64codec.decode_d64(l.data)
        m = N64Map.from_lump(l, nm)
        orig = Wad.from_bytes(raw)
        rt = all(a.data == b.data for a, b in zip(orig.lumps, m.to_wad().lumps))
        res["roundtrip_ok"] &= rt
        v = validate(m, len(d64.textures))
        vi = limits.visibility_estimate(m) if vis else None
        est, _ = m.memory_estimate()
        res["maps"].append({"map": nm, "raw": len(raw), "compressed": len(l.data), "roundtrip": rt,
                            "stats": v["stats"], "errors": v["errors"], "warnings": v["warnings"],
                            "vis": (vi["max_subsectors"], vi["max_sprites"]) if vi else None,
                            "zone_estimate": est})
    os.makedirs(outdir, exist_ok=True)
    json.dump(res, open(os.path.join(outdir, "originals.json"), "w"), indent=1)
    return res
