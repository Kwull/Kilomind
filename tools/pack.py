#!/usr/bin/env python3
"""The first packer for the Pi program: LZ77 with an adaptive binary range coder.

Replaced by tools/cmpack.c (context mixing), which packs about 10% better. What is still
used from here is the call filter (--filter). The LZ packer is kept for comparison; its
unpacker (108 instructions) is no longer in the tree.

The Pi firmware can unpack gzip by itself, but deflate is a weak model for
machine code. This packer codes every decision as a bit with a learned
probability (as LZMA does), with contexts that fit AArch64 code: literals are
predicted per byte position inside the 4-byte instruction. The unpacker is
src/unpack.S, about 85 instructions, and sits in front of the packed data.

Stream: bits from one range coder.
  match flag [after literal / after match]
  literal: 8 bits, high first, context = (position & 3, bits so far)
  match:   rep flag; if 0: offset - 1 as a number; then length - MINLEN as a number
  number:  bit 0, then per further bit: a "more" flag and the bit (low bit first),
           each with its own probability per bit position

Usage: pack.py IN OUT.bin      (OUT.bin = packed stream only; the Makefile puts the unpacker in front)
       pack.py --test IN       (pack, unpack in Python, compare, print sizes)
"""
import sys

KBITS, MOVE = 11, 4
P_MATCH, P_REP, P_OFF, P_LEN, P_LIT, NPROB = 0, 2, 4, 68, 324, 324 + 4 * 256
MINLEN = 2


class Enc:
    def __init__(self):
        self.low, self.rng, self.cache, self.csize, self.out = 0, 0xFFFFFFFF, 0, 1, bytearray()
        self.p = [1024] * NPROB

    def shift(self):
        if self.low < 0xFF000000 or self.low >= 1 << 32:
            carry = self.low >> 32
            c = self.cache
            while self.csize:
                self.out.append((c + carry) & 0xFF)
                c = 0xFF
                self.csize -= 1
            self.cache = (self.low >> 24) & 0xFF
        self.csize += 1
        self.low = (self.low & 0x00FFFFFF) << 8

    def bit(self, i, b):
        bound = (self.rng >> KBITS) * self.p[i]
        if b == 0:
            self.rng = bound
            self.p[i] += (2048 - self.p[i]) >> MOVE
        else:
            self.low += bound
            self.rng -= bound
            self.p[i] -= self.p[i] >> MOVE
        while self.rng < 1 << 24:
            self.rng = (self.rng << 8) & 0xFFFFFFFF
            self.shift()

    def number(self, base, v):
        i = 0
        while True:
            self.bit(base + 2 * i, v & 1)
            v >>= 1
            self.bit(base + 2 * i + 1, 1 if v else 0)
            if not v:
                return
            i += 1

    def finish(self):
        for _ in range(5):
            self.shift()
        return bytes(self.out[1:])


def cost_tables(p):
    import math
    return [(-math.log2(x / 2048), -math.log2(1 - x / 2048)) for x in p]


def parse(data):
    """Greedy parse with one step of look-ahead. Returns a list of (literal) or (offset, length)."""
    n = len(data)
    head = {}
    ops, i, last = [], 0, 0

    def longest(i):
        best_len, best_off = 0, 0
        if last and i >= last:
            l = 0
            while i + l < n and data[i + l] == data[i + l - last]:
                l += 1
            if l >= MINLEN:
                best_len, best_off = l + 1, last            # a repeated offset is cheap: prefer it
        key = data[i:i + 3]
        for j in reversed(head.get(key, [])[-400:]):
            l = 0
            while i + l < n and data[i + l] == data[j + l]:
                l += 1
            off = i - j
            score = l - (1 if off > 2048 else 0)
            if l >= 3 and score > best_len:
                best_len, best_off = score, off
        if best_off:
            l = 0
            while i + l < n and data[i + l] == data[i + l - best_off]:
                l += 1
            return l, best_off
        return 0, 0

    def add(i):
        if i + 3 <= n:
            head.setdefault(data[i:i + 3], []).append(i)

    while i < n:
        l, off = longest(i)
        if l:
            add(i)
            l2, off2 = longest(i + 1) if i + 1 < n else (0, 0)
            if l2 > l + 1:
                ops.append((data[i],))
                i += 1
                continue
            ops.append((off, l))
            for k in range(1, l):
                add(i + k)
            i += l
            last = off
        else:
            add(i)
            ops.append((data[i],))
            i += 1
    return ops


def emit(e, data, ops):
    pos, state, last = 0, 0, 0
    for op in ops:
        if len(op) == 1:
            e.bit(P_MATCH + state, 0)
            sym, b = 1, op[0]
            base = P_LIT + (pos & 3) * 256
            for k in range(7, -1, -1):
                bit = (b >> k) & 1
                e.bit(base + sym, bit)
                sym = sym * 2 + bit
            pos += 1
            state = 0
        else:
            off, l = op
            e.bit(P_MATCH + state, 1)
            if off == last:
                e.bit(P_REP, 1)
            else:
                e.bit(P_REP, 0)
                e.number(P_OFF, off - 1)
                last = off
            e.number(P_LEN + 64 * (pos & 3), l - MINLEN)
            pos += l
            state = 1
    return e


def matches(data):
    """Per position: list of (length, offset), the nearest offset for every length reached."""
    n = len(data)
    head, out = {}, []
    for i in range(n):
        found, best = [], MINLEN - 1
        if i + 2 <= n:
            key2 = data[i:i + 2]
            for j in reversed(head.get(key2, [])[-600:]):
                l = 2
                while i + l < n and data[i + l] == data[j + l]:
                    l += 1
                if l > best:
                    found.append((l, i - j))
                    best = l
            head.setdefault(key2, []).append(i)
        out.append(found)
    return out


def optimal(data, probs, cand):
    """Cheapest parse for fixed bit prices taken from the probabilities of an earlier pass."""
    import math
    c0 = [-math.log2(x / 2048) for x in probs]
    c1 = [-math.log2(1 - x / 2048) for x in probs]
    n = len(data)

    def num(base, v):
        t, i = 0.0, 0
        while True:
            t += c1[base + 2 * i] if v & 1 else c0[base + 2 * i]
            v >>= 1
            if not v:
                return t + c0[base + 2 * i + 1]
            t += c1[base + 2 * i + 1]
            i += 1

    lenc = [[num(P_LEN + 64 * q, l) for l in range(n + 1)] for q in range(4)]
    offc = {}
    INF = 1e18
    cost = [INF] * (n + 1)
    prev = [None] * (n + 1)          # (from, op, state after, last offset after)
    cost[0] = 0.0
    prev[0] = (0, None, 0, 0)
    for i in range(n):
        ci = cost[i]
        _, _, state, last = prev[i]
        b, sym, t = data[i], 1, c0[P_MATCH + state]
        base = P_LIT + (i & 3) * 256
        for k in range(7, -1, -1):
            bit = (b >> k) & 1
            t += c1[base + sym] if bit else c0[base + sym]
            sym = sym * 2 + bit
        if ci + t < cost[i + 1]:
            cost[i + 1] = ci + t
            prev[i + 1] = (i, (b,), 0, last)
        m = c1[P_MATCH + state]
        if last and i >= last:
            l = 0
            while i + l < n and data[i + l] == data[i + l - last]:
                l += 1
            for ll in range(MINLEN, l + 1):
                t = ci + m + c1[P_REP] + lenc[i & 3][ll - MINLEN]
                if t < cost[i + ll]:
                    cost[i + ll] = t
                    prev[i + ll] = (i, (last, ll), 1, last)
        lo = MINLEN
        for l, off in cand[i]:
            if off not in offc:
                offc[off] = num(P_OFF, off - 1)
            oc = ci + m + c0[P_REP] + offc[off]
            for ll in range(lo, l + 1):
                t = oc + lenc[i & 3][ll - MINLEN]
                if t < cost[i + ll]:
                    cost[i + ll] = t
                    prev[i + ll] = (i, (off, ll), 1, off)
            lo = l + 1
    ops, i = [], n
    while i:
        j, op, _, _ = prev[i]
        ops.append(op)
        i = j
    return ops[::-1]


def encode(data):
    ops = parse(data)
    cand = matches(data)
    best = None
    for _ in range(6):
        e = emit(Enc(), data, ops)
        probs = e.p[:]
        out = e.finish()
        if best is None or len(out) < len(best):
            best = out
        ops = optimal(data, probs, cand)
    out = emit(Enc(), data, ops).finish()
    return out if len(out) < len(best) else best


def decode(packed, n):
    p = [1024] * NPROB
    src = iter(packed + bytes(8))
    code = 0
    for _ in range(4):
        code = (code << 8) | next(src)
    st = {"rng": 0xFFFFFFFF, "code": code}

    def bit(i):
        bound = (st["rng"] >> KBITS) * p[i]
        if st["code"] < bound:
            st["rng"] = bound
            p[i] += (2048 - p[i]) >> MOVE
            b = 0
        else:
            st["code"] -= bound
            st["rng"] -= bound
            p[i] -= p[i] >> MOVE
            b = 1
        while st["rng"] < 1 << 24:
            st["rng"] = (st["rng"] << 8) & 0xFFFFFFFF
            st["code"] = ((st["code"] << 8) | next(src)) & 0xFFFFFFFF
        return b

    def number(base):
        v, i = 0, 0
        while True:
            v |= bit(base + 2 * i) << i
            if not bit(base + 2 * i + 1):
                return v
            i += 1

    out = bytearray()
    state, last = 0, 0
    while len(out) < n:
        if not bit(P_MATCH + state):
            sym = 1
            base = P_LIT + (len(out) & 3) * 256
            while sym < 256:
                sym = sym * 2 + bit(base + sym)
            out.append(sym & 0xFF)
            state = 0
        else:
            if not bit(P_REP):
                last = number(P_OFF) + 1
            l = number(P_LEN + 64 * (len(out) & 3)) + MINLEN
            for _ in range(l):
                out.append(out[-last])
            state = 1
    return bytes(out)


def bl_filter(data, code_end=None):
    """Call instructions (bl) get the target's word number in place of the distance.
    Calls of the same routine then look alike. The unpacker turns them back."""
    import struct
    rest = b""
    if code_end is not None:            # only the code part is treated; text, tables and font stay as they are
        data, rest = data[:code_end], data[code_end:]
    w = list(struct.unpack("<%dI" % (len(data) // 4), data))
    for i, x in enumerate(w):
        if x >> 26 == 0x25:
            w[i] = 0x94000000 | ((x + i) & 0x3FFFFFF)
    # Every word is then stored highest byte first: an instruction's opcode is in its high
    # bits, and this way the packer's models see it before the operands.
    return struct.pack(">%dI" % len(w), *w) + rest


def main():
    if sys.argv[1] == "--test":
        data = open(sys.argv[2], "rb").read()
        packed = encode(data)
        assert decode(packed, len(data)) == data
        print(f"{len(data)} -> {len(packed)} bytes, unpacks correctly")
        return
    if sys.argv[1] == "--filter":       # only the call filter, for tools/cmpack.c: IN OUT SIZE.inc
        data = open(sys.argv[2], "rb").read()
        data += bytes(-len(data) % 4)
        open(sys.argv[3], "wb").write(bl_filter(data, int(sys.argv[5]) if len(sys.argv) > 5 else None))
        open(sys.argv[4], "w").write(f".equ UNPACKED_SIZE, {len(data)}\n")
        return
    data = open(sys.argv[1], "rb").read()
    data += bytes(-len(data) % 4)
    packed = encode(data)
    assert decode(packed, len(data)) == data
    open(sys.argv[2], "wb").write(packed)
    open(sys.argv[2] + ".inc", "w").write(f".equ UNPACKED_SIZE, {len(data)}\n")
    print(f"{sys.argv[1]}: {len(data)} -> {len(packed)} bytes packed")


if __name__ == "__main__":
    main()
