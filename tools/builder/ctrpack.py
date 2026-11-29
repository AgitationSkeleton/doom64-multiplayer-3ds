"""ctrpack.py - put game data into the prebuilt Doom 64 Multiplayer 3DS programs, without devkitPro or makerom.

Standard library only. Two outputs, both from templates built once by the developers (engine/):

  * .3dsx (Homebrew Launcher): the engine .3dsx (code + icon, no RomFS) with a RomFS image appended and its
    offset written into the extended header - what 3dsxtool --romfs does.
  * .cia (installable): the engine CIA (makerom output with a placeholder RomFS) with its NCCH RomFS replaced by
    an IVFC-hashed one, and every size and hash that depends on it updated: NCCH header (content size, RomFS size,
    hash region, RomFS superblock hash), TMD content record (size, SHA-256), TMD info-record hash, CIA header
    content size. The signatures are fake, as makerom's are for homebrew; CFW installers (FBI) accept them.

The RomFS image ("level 3") follows 3dbrew's RomFS description and is byte-identical to the image 3dsxtool and
makerom build from the same folder (checked by tools/builder/selftest.py against their real output).
"""
import hashlib
import struct

MEDIA = 0x200
EMPTY = 0xFFFFFFFF


def _align(n, a):
    return (n + a - 1) // a * a


# ---------------------------------------------------------------------------------------------- RomFS level 3

def _hash_count(n):
    # 3dsxtool / makerom: the number of hash buckets for n entries
    if n < 3:
        return 3
    if n < 19:
        return n | 1
    while any(n % p == 0 for p in (2, 3, 5, 7, 11, 13, 17)):
        n += 1
    return n


def _path_hash(parent, name):
    h = parent ^ 123456789
    units = name.encode("utf-16-le")
    for i in range(0, len(units), 2):
        h = ((h >> 5) | (h << 27)) & 0xFFFFFFFF
        h ^= units[i] | (units[i + 1] << 8)
    return h


class _Dir:
    def __init__(self, name, parent):
        self.name, self.parent = name, parent
        self.dirs, self.files = [], []
        self.off = 0


class _File:
    def __init__(self, name, parent, data):
        self.name, self.parent, self.data = name, parent, data
        self.off = 0
        self.data_off = 0


def build_romfs(tree, style="3dsxtool"):
    """tree: {"dir": {"file.ext": bytes, "sub": {...}}, "file": bytes} -> RomFS level-3 image (bytes).
    Like 3dsxtool: entries in name order, each new one put at the head of its parent's child list (so the
    sibling links run backwards), file data packed at 4 bytes. style="makerom": siblings in name order, file data
    at 16 bytes, as makerom builds a CIA's RomFS."""
    fwd = style == "makerom"
    data_align = 16 if fwd else 4
    root = _Dir("", None)

    def fill(d, node):
        for name in sorted(node):
            v = node[name]
            if isinstance(v, dict):
                sub = _Dir(name, d)
                d.dirs.append(sub)
                fill(sub, v)
            else:
                d.files.append(_File(name, d, bytes(v)))
    fill(root, tree)

    # order: directories breadth first (root, then each level), files grouped by directory in the same order
    dirs, q = [], [root]
    while q:
        d = q.pop(0)
        dirs.append(d)
        q.extend(d.dirs)
    files = [f for d in dirs for f in d.files]

    def ename(name):
        return name.encode("utf-16-le")

    off = 0
    for d in dirs:
        d.off = off
        off += 0x18 + _align(len(ename(d.name)), 4)
    dir_table_size = off
    off = 0
    for f in files:
        f.off = off
        off += 0x20 + _align(len(ename(f.name)), 4)
    file_table_size = off

    data_off = 0
    for f in files:
        data_off = _align(data_off, data_align)
        f.data_off = data_off
        data_off += len(f.data)

    nd, nf = _hash_count(len(dirs)), _hash_count(len(files))
    dir_hash = [EMPTY] * nd
    file_hash = [EMPTY] * nf
    dir_next, file_next = {}, {}
    for d in dirs:
        pofs = d.parent.off if d.parent else 0
        b = _path_hash(pofs, d.name) % nd
        dir_next[id(d)] = dir_hash[b]
        dir_hash[b] = d.off
    for f in files:
        b = _path_hash(f.parent.off, f.name) % nf
        file_next[id(f)] = file_hash[b]
        file_hash[b] = f.off

    dt = bytearray()
    for d in dirs:
        n = ename(d.name)
        sib = EMPTY
        if d.parent:
            i = d.parent.dirs.index(d)
            if fwd:
                sib = d.parent.dirs[i + 1].off if i + 1 < len(d.parent.dirs) else EMPTY
            else:
                sib = d.parent.dirs[i - 1].off if i > 0 else EMPTY
        dt += struct.pack("<6I", d.parent.off if d.parent else 0, sib,
                          d.dirs[0 if fwd else -1].off if d.dirs else EMPTY,
                          d.files[0 if fwd else -1].off if d.files else EMPTY,
                          dir_next[id(d)], len(n))
        dt += n + b"\0" * (_align(len(n), 4) - len(n))
    ft = bytearray()
    for f in files:
        n = ename(f.name)
        i = f.parent.files.index(f)
        if fwd:
            sib = f.parent.files[i + 1].off if i + 1 < len(f.parent.files) else EMPTY
        else:
            sib = f.parent.files[i - 1].off if i > 0 else EMPTY
        ft += struct.pack("<IIQQII", f.parent.off, sib, f.data_off, len(f.data), file_next[id(f)], len(n))
        ft += n + b"\0" * (_align(len(n), 4) - len(n))
    assert len(dt) == dir_table_size and len(ft) == file_table_size

    hdr_size = 0x28
    o_dh = hdr_size
    o_dt = o_dh + nd * 4
    o_fh = o_dt + len(dt)
    o_ft = o_fh + nf * 4
    o_data = _align(o_ft + len(ft), 0x10)
    out = bytearray(struct.pack("<10I", hdr_size, o_dh, nd * 4, o_dt, len(dt), o_fh, nf * 4, o_ft, len(ft), o_data))
    out += struct.pack("<%dI" % nd, *dir_hash) + dt + struct.pack("<%dI" % nf, *file_hash) + ft
    out += b"\0" * (o_data - len(out))
    for f in files:
        out += b"\0" * (o_data + f.data_off - len(out))
        out += f.data
    return bytes(out)


# ---------------------------------------------------------------------------------------------- .3dsx

def make_3dsx(engine, romfs):
    """engine: a .3dsx with an extended header and no RomFS. Returns the .3dsx with `romfs` appended."""
    e = bytearray(engine)
    if e[:4] != b"3DSX" or struct.unpack_from("<H", e, 4)[0] < 0x2C:
        raise ValueError("not a 3DSX with an extended header")
    if struct.unpack_from("<I", e, 0x28)[0]:
        raise ValueError("the engine .3dsx already has a RomFS")
    struct.pack_into("<I", e, 0x28, len(e))
    return bytes(e) + romfs


# ---------------------------------------------------------------------------------------------- IVFC (NCCH RomFS)

def _sha(b):
    return hashlib.sha256(b).digest()


def _hash_blocks(data, bs):
    out = bytearray()
    for i in range(0, len(data), bs):
        blk = data[i:i + bs]
        if len(blk) < bs:
            blk = blk + b"\0" * (bs - len(blk))
        out += _sha(blk)
    return bytes(out)


def build_ivfc(level3, log2=12):
    """RomFS level 3 -> the NCCH RomFS section (IVFC header, master hash, level 3, level 1, level 2) and the
    size of its hash region (header + master hash), in bytes before media alignment."""
    bs = 1 << log2
    l2 = _hash_blocks(level3, bs)
    l1 = _hash_blocks(l2, bs)
    master = _hash_blocks(l1, bs)
    # logical offsets: level 1 at 0, each next level aligned to its block size
    lo1 = 0
    lo2 = _align(lo1 + len(l1), bs)
    lo3 = _align(lo2 + len(l2), bs)
    hdr = struct.pack("<4sII", b"IVFC", 0x10000, len(master))
    for lo, size in ((lo1, len(l1)), (lo2, len(l2)), (lo3, len(level3))):
        hdr += struct.pack("<QQII", lo, size, log2, 0)
    hdr += struct.pack("<I", 0x5C)          # header size
    hdr += b"\0" * (0x60 - len(hdr))
    head = hdr + master
    hash_region = len(head)
    # physical: level 3 first (after the header, block aligned), then level 1, then level 2
    out = bytearray(head)
    out += b"\0" * (_align(len(out), bs) - len(out))
    out += level3
    out += b"\0" * (_align(len(out), bs) - len(out))
    out += l1
    out += b"\0" * (_align(len(out), bs) - len(out))
    out += l2
    out += b"\0" * (_align(len(out), bs) - len(out))      # makerom pads the section to a whole block
    return bytes(out), hash_region


# ---------------------------------------------------------------------------------------------- CIA

def _cia_layout(c):
    hdr_size, typ, ver, cert, tik, tmd, meta, content = struct.unpack_from("<IHHIIIIQ", c, 0)
    o_cert = _align(hdr_size, 64)
    o_tik = _align(o_cert + cert, 64)
    o_tmd = _align(o_tik + tik, 64)
    o_content = _align(o_tmd + tmd, 64)
    o_meta = _align(o_content + content, 64)
    return dict(hdr=hdr_size, cert=cert, tik=tik, tmd=tmd, meta=meta, content=content,
                o_cert=o_cert, o_tik=o_tik, o_tmd=o_tmd, o_content=o_content, o_meta=o_meta)


_SIG_SIZES = {0x10000: 0x200 + 0x3C, 0x10001: 0x100 + 0x3C, 0x10002: 0x3C + 0x40,
              0x10003: 0x200 + 0x3C, 0x10004: 0x100 + 0x3C, 0x10005: 0x3C + 0x40}


def make_cia(template, romfs_level3):
    """template: the engine CIA (one content: the NCCH, unencrypted). Returns the CIA with the given RomFS."""
    c = bytearray(template)
    L = _cia_layout(c)
    tmd_off = L["o_tmd"]
    sig_type = struct.unpack_from(">I", c, tmd_off)[0]
    th = tmd_off + 4 + _SIG_SIZES[sig_type]               # TMD header
    ncontents = struct.unpack_from(">H", c, th + 0x9E)[0]
    if ncontents != 1:
        raise ValueError("engine CIA: expected one content, found %d" % ncontents)
    info = th + 0xC4                                        # 64 content info records
    chunk = info + 64 * 0x24                                # content chunk records
    ctype = struct.unpack_from(">H", c, chunk + 6)[0]
    if ctype & 1:
        raise ValueError("engine CIA: the content is encrypted")

    nc = L["o_content"]
    ncch = bytearray(c[nc:nc + L["content"]])
    if ncch[0x100:0x104] != b"NCCH":
        raise ValueError("engine CIA: no NCCH")
    unit = MEDIA << ncch[0x188 + 6]
    if not (ncch[0x188 + 7] & 4):
        raise ValueError("engine CIA: the NCCH is encrypted (build it with NoCrypto)")
    romfs_off = struct.unpack_from("<I", ncch, 0x1B0)[0] * unit
    if not romfs_off:
        raise ValueError("engine CIA: the NCCH has no RomFS")

    section, hash_region = build_ivfc(romfs_level3)
    section += b"\0" * (_align(len(section), unit) - len(section))
    new = ncch[:romfs_off] + section
    struct.pack_into("<I", new, 0x104, len(new) // unit)                       # NCCH content size
    struct.pack_into("<I", new, 0x1B4, len(section) // unit)                   # RomFS size
    hr_units = _align(hash_region, unit) // unit
    struct.pack_into("<I", new, 0x1B8, hr_units)                               # RomFS hash region size
    new[0x1E0:0x200] = _sha(bytes(section[:hr_units * unit]))                  # RomFS superblock hash

    # TMD: content size and hash, then the info record hash and the header's hash of the info records
    struct.pack_into(">Q", c, chunk + 8, len(new))
    c[chunk + 0x10:chunk + 0x30] = _sha(bytes(new))
    count = struct.unpack_from(">H", c, info + 2)[0]
    c[info + 4:info + 0x24] = _sha(bytes(c[chunk:chunk + 0x30 * count]))
    c[th + 0xA4:th + 0xC4] = _sha(bytes(c[info:info + 64 * 0x24]))

    meta = bytes(c[L["o_meta"]:L["o_meta"] + L["meta"]]) if L["meta"] else b""
    out = bytearray(c[:nc]) + new
    struct.pack_into("<Q", out, 0x18, len(new))                                # CIA header content size
    if meta:
        out += b"\0" * (_align(len(out), 64) - len(out))
        out += meta
    return bytes(out)
