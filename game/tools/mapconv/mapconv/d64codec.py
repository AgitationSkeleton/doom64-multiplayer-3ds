"""Doom 64 lump codecs (pure Python).

* decode_d64 / encode_d64 : the adaptive-Huffman + LZ scheme of DecodeD64() in
  DOOM64-RE decodes.c.  Map lumps (MAPxx) in DOOM64.WAD use this method.
* decode_jaguar : the Jaguar LZSS scheme (other compressed lumps).

The encoder emits a valid D64 bit stream that the engine's DecodeD64 decodes;
it is not byte-identical to GEC's EncodeD64 (the decoder only needs literal /
copy codes and offsets in range: copy length 3..64, distance >= length,
distance - length <= 21839).
"""

SHIFT_TABLE = (4, 6, 8, 10, 12, 14)
OFFSET_TABLE = []
_v = 0
for _s in SHIFT_TABLE:
    OFFSET_TABLE.append(_v)
    _v += 1 << _s
OFFSET_MAX = _v - 1                 # 21839
# NOTE: wadutil64 sizes the ring OFFSET_MAX + 64 = 21903; DOOM64-RE decodes.c
# uses OFFSET_MAX + 63 = 21902.  They differ only for a copy at the maximum
# distance (21903); none of the 33 original maps uses one, and our encoder never
# emits a distance above 21901, so output decodes identically with either.
# The frequency table is int16 in C and can wrap on large lumps (MAP07 needs
# this), so the Huffman model below emulates int16 arithmetic.
WINDOW_SIZE = OFFSET_MAX + 64      # 21903
SAFE_MAX_DIST = OFFSET_MAX + 62    # 21901
OFFSET_END = [OFFSET_TABLE[i + 1] - 1 if i < 5 else OFFSET_MAX for i in range(6)]


class _Huff:
    """Adaptive Huffman tables (DecodeTable / array01 in decodes.c)."""

    def __init__(self):
        self.even = [0] * 629
        self.odd = [0] * 629
        self.incr = [0] * 1258
        self.freq = [0] * 1258
        for v in range(2, 1258):
            self.incr[v] = v // 2
            self.freq[v] = 1
        for e in range(1, 629):
            self.odd[e] = 2 * e + 1
            self.even[e] = 2 * e

    def _check(self, a0, a1):
        incr, freq, even, odd = self.incr, self.freq, self.even, self.odd
        idb1 = a0
        while True:
            idb2 = incr[idb1]
            v = freq[a1] + freq[a0]   # int16 arithmetic, as in the C tables
            freq[idb2] = ((v + 0x8000) & 0xFFFF) - 0x8000
            a0 = idb2
            if idb2 != 1:
                idb1 = incr[idb2]
                idb2 = even[idb1]
                a1 = idb2
                if a0 == idb2:
                    a1 = odd[idb1]
            idb1 = a0
            if a0 == 1:
                break
        if freq[1] != 0x7D0:
            return
        freq[1] >>= 1
        for i in range(2, 1258):
            freq[i] >>= 1

    def update(self, tblpos):
        incr, freq, even, odd = self.incr, self.freq, self.even, self.odd
        idb1 = tblpos + 0x275
        freq[idb1] = ((freq[idb1] + 1 + 0x8000) & 0xFFFF) - 0x8000
        if incr[idb1] == 1:
            return
        tmp = idb1                      # tmpIncrTbl = &incr[tmp]
        idb2 = incr[tmp]
        if idb1 == even[idb2]:
            self._check(idb1, odd[idb2])
        else:
            self._check(idb1, even[idb2])
        while True:
            incridx = incr[idb2]
            evenval = even[incridx]
            idb3 = odd[incridx] if idb2 == evenval else evenval
            if freq[idb3] < freq[idb1]:
                if idb2 == evenval:
                    odd[incridx] = idb1
                else:
                    even[incridx] = idb1
                evenval = even[idb2]
                if idb1 == evenval:
                    idb4 = odd[idb2]
                    even[idb2] = idb3
                else:
                    idb4 = evenval
                    odd[idb2] = idb3
                incr[idb3] = idb2
                incr[tmp] = incridx
                self._check(idb3, idb4)
                tmp = idb3
            idb1 = incr[tmp]
            tmp = idb1
            idb2 = incr[tmp]
            if idb2 == 1:
                break

    def code_bits(self, sym):
        """Bits (MSB first) of the current code for symbol sym."""
        bits = []
        lc = sym + 0x275
        odd, incr = self.odd, self.incr
        while lc > 1:
            p = incr[lc]
            bits.append(1 if odd[p] == lc else 0)
            lc = p
        bits.reverse()
        return bits


def decode_d64(data, max_out=None):
    h = _Huff()
    pos = 0
    bitcnt = 0
    bitbuf = 0
    n = len(data)
    out = bytearray()
    window = bytearray(WINDOW_SIZE)
    wpos = 0
    even, odd = h.even, h.odd

    while True:
        lk = 1
        while lk < 0x275:
            if bitcnt < 1:
                bitbuf = data[pos] if pos < n else 0
                pos += 1
                bitcnt = 8
            bitcnt -= 1
            b = bitbuf & 0x80
            bitbuf = (bitbuf << 1) & 0xFF
            lk = odd[lk] if b else even[lk]
        sym = lk - 0x275
        h.update(sym)
        if sym == 256:
            break
        if pos > n + 8:
            raise ValueError("D64 stream overrun")
        if sym < 256:
            out.append(sym)
            window[wpos] = sym
            wpos += 1
            if wpos == WINDOW_SIZE:
                wpos = 0
        else:
            sp = (sym - 257) // 62
            cnt = sym - sp * 62 - 254
            r = 0
            for i in range(SHIFT_TABLE[sp]):
                if bitcnt < 1:
                    bitbuf = data[pos] if pos < n else 0
                    pos += 1
                    bitcnt = 8
                bitcnt -= 1
                if bitbuf & 0x80:
                    r |= 1 << i
                bitbuf = (bitbuf << 1) & 0xFF
            cp = wpos - (OFFSET_TABLE[sp] + r + cnt)
            if cp < 0:
                cp += WINDOW_SIZE
            for _ in range(cnt):
                b = window[cp]
                out.append(b)
                window[wpos] = b
                wpos += 1
                cp += 1
                if wpos == WINDOW_SIZE:
                    wpos = 0
                if cp == WINDOW_SIZE:
                    cp = 0
        if max_out is not None and len(out) > max_out:
            raise ValueError("D64 output overrun")
    return bytes(out)


def encode_d64(data, chain=48):
    """Compress bytes with the D64 scheme (greedy LZ + one-step lazy matching)."""
    data = bytes(data)
    h = _Huff()
    out = bytearray()
    acc = 0
    nacc = 0
    n = len(data)

    def put_bits(bits):
        nonlocal acc, nacc
        for b in bits:
            acc = (acc << 1) | b
            nacc += 1
            if nacc == 8:
                out.append(acc)
                acc = 0
                nacc = 0

    def put_sym(sym):
        put_bits(h.code_bits(sym))
        h.update(sym)

    heads = {}
    prev = [-1] * (n + 1)
    maxdist = SAFE_MAX_DIST
    inserted = [False] * (n + 1)

    def insert(i):
        if i + 2 < n and not inserted[i]:
            inserted[i] = True
            k = data[i:i + 3]
            prev[i] = heads.get(k, -1)
            heads[k] = i

    def find(i):
        if i + 2 >= n:
            return 0, 0
        best = 0
        bdist = 0
        cand = heads.get(data[i:i + 3], -1)
        if cand == i:
            cand = prev[cand]
        steps = 0
        lim = min(64, n - i)
        while cand >= 0 and steps < chain:
            d = i - cand
            if d > maxdist:
                break
            steps += 1
            ml = min(lim, d)         # distance must be >= length
            if ml >= 3 and ml > best and data[cand + best] == data[i + best]:
                l = 3
                while l < ml and data[cand + l] == data[i + l]:
                    l += 1
                if l > best and (d - l) <= OFFSET_MAX:
                    best, bdist = l, d
                    if l == lim:
                        break
            cand = prev[cand]
        if best < 3:
            return 0, 0
        return best, bdist

    i = 0
    pending = None
    while i < n:
        if pending is not None:
            l, d = pending
            pending = None
        else:
            l, d = find(i)
        insert(i)
        if l >= 3:
            l2, d2 = find(i + 1)
            if l2 > l + 1:
                put_sym(data[i])
                i += 1
                pending = (l2, d2)
                continue
            off = d - l
            sp = 0
            while sp < 5 and off > OFFSET_END[sp]:
                sp += 1
            put_sym(257 + sp * 62 + (l - 3))
            v = off - OFFSET_TABLE[sp]
            put_bits([(v >> b) & 1 for b in range(SHIFT_TABLE[sp])])
            for j in range(i + 1, i + l):
                insert(j)
            i += l
        else:
            put_sym(data[i])
            i += 1
    put_sym(256)
    if nacc:
        out.append((acc << (8 - nacc)) & 0xFF)
    return bytes(out)


def decode_jaguar(data):
    out = bytearray()
    i = 0
    getid = 0
    idbyte = 0
    while True:
        if not getid:
            idbyte = data[i]
            i += 1
        getid = (getid + 1) & 7
        if idbyte & 1:
            pos = (data[i] << 4) | (data[i + 1] >> 4)
            ln = (data[i + 1] & 0xF) + 1
            i += 2
            if ln == 1:
                break
            src = len(out) - pos - 1
            for k in range(ln):
                out.append(out[src + k])
        else:
            out.append(data[i])
            i += 1
        idbyte >>= 1
    return bytes(out)
