#!/usr/bin/env python3
"""Minimal GGUF reader: metadata, tensor list, raw tensor data.

Usage as a tool:
  gguf.py info FILE_OR_URL      print model parameters and the tensor types used
  gguf.py tensors FILE_OR_URL   list every tensor

A URL is read with HTTP range requests, so only the header is downloaded.
"""
import io
import struct
import sys
import urllib.request

TYPE_NAMES = {
    0: "F32", 1: "F16", 2: "Q4_0", 3: "Q4_1", 6: "Q5_0", 7: "Q5_1", 8: "Q8_0", 9: "Q8_1",
    10: "Q2_K", 11: "Q3_K", 12: "Q4_K", 13: "Q5_K", 14: "Q6_K", 15: "Q8_K",
    16: "IQ2_XXS", 17: "IQ2_XS", 18: "IQ3_XXS", 19: "IQ1_S", 20: "IQ4_NL", 21: "IQ3_S",
    22: "IQ2_S", 23: "IQ4_XS", 24: "I8", 25: "I16", 26: "I32", 27: "I64", 28: "F64",
    29: "IQ1_M", 30: "BF16",
}
# (bytes per block, weights per block)
BLOCK = {
    "F32": (4, 1), "F16": (2, 1), "BF16": (2, 1), "Q4_0": (18, 32), "Q8_0": (34, 32),
    "Q2_K": (84, 256), "Q3_K": (110, 256), "Q4_K": (144, 256), "Q5_K": (176, 256),
    "Q6_K": (210, 256), "IQ3_S": (110, 256), "IQ4_XS": (136, 256), "IQ3_XXS": (98, 256),
    "IQ2_XXS": (66, 256), "IQ2_XS": (74, 256), "IQ2_S": (82, 256), "IQ4_NL": (18, 32),
    "I8": (1, 1), "I16": (2, 1), "I32": (4, 1), "I64": (8, 1), "F64": (8, 1),
}


class HttpFile:
    """Read-only file object over HTTP range requests, with a growing prefix cache."""

    def __init__(self, url, chunk=8 << 20):
        self.url, self.chunk, self.buf, self.pos = url, chunk, b"", 0

    def _fill(self, upto):
        while len(self.buf) < upto:
            start = len(self.buf)
            req = urllib.request.Request(self.url, headers={"Range": f"bytes={start}-{start + self.chunk - 1}"})
            with urllib.request.urlopen(req, timeout=120) as r:
                data = r.read()
            if not data:
                break
            self.buf += data

    def read(self, n):
        self._fill(self.pos + n)
        out = self.buf[self.pos:self.pos + n]
        self.pos += len(out)
        return out

    def tell(self):
        return self.pos

    def seek(self, pos):
        self.pos = pos


class Tensor:
    def __init__(self, name, dims, type_id, offset):
        self.name, self.dims, self.type_id, self.offset = name, dims, type_id, offset
        self.type = TYPE_NAMES.get(type_id, f"type{type_id}")
        n = 1
        for d in dims:
            n *= d
        self.count = n
        bpb, wpb = BLOCK.get(self.type, (0, 1))
        self.nbytes = n // wpb * bpb


class GGUF:
    def __init__(self, f):
        self.f = f
        rd = self._rd
        magic = f.read(4)
        if magic != b"GGUF":
            raise ValueError("not a GGUF file")
        self.version = rd("<I")
        n_tensors, n_kv = rd("<Q"), rd("<Q")
        self.meta = {}
        for _ in range(n_kv):
            key = self._str()
            self.meta[key] = self._value(rd("<I"))
        self.tensors = []
        for _ in range(n_tensors):
            name = self._str()
            nd = rd("<I")
            dims = [rd("<Q") for _ in range(nd)]
            type_id = rd("<I")
            offset = rd("<Q")
            self.tensors.append(Tensor(name, dims, type_id, offset))
        align = self.meta.get("general.alignment", 32)
        self.data_start = (f.tell() + align - 1) // align * align
        self.by_name = {t.name: t for t in self.tensors}

    def _rd(self, fmt):
        return struct.unpack(fmt, self.f.read(struct.calcsize(fmt)))[0]

    def _str(self):
        n = self._rd("<Q")
        return self.f.read(n).decode("utf-8", errors="replace")

    def _value(self, t):
        rd = self._rd
        simple = {0: "<B", 1: "<b", 2: "<H", 3: "<h", 4: "<I", 5: "<i", 6: "<f", 10: "<Q", 11: "<q", 12: "<d"}
        if t in simple:
            return rd(simple[t])
        if t == 7:
            return bool(rd("<B"))
        if t == 8:
            return self._str()
        if t == 9:
            et, n = rd("<I"), rd("<Q")
            if et in simple:
                fmt = simple[et]
                size = struct.calcsize(fmt)
                raw = self.f.read(size * n)
                return list(struct.unpack("<" + fmt[1] * n, raw))
            return [self._value(et) for _ in range(n)]
        raise ValueError(f"unknown metadata type {t}")

    def raw(self, name):
        """Raw bytes of a tensor (local files only)."""
        t = self.by_name[name]
        self.f.seek(self.data_start + t.offset)
        return self.f.read(t.nbytes)


def open_gguf(path):
    if path.startswith("http://") or path.startswith("https://"):
        return GGUF(HttpFile(path))
    return GGUF(open(path, "rb"))


def main():
    cmd, path = sys.argv[1], sys.argv[2]
    g = open_gguf(path)
    if cmd == "tensors":
        for t in g.tensors:
            print(f"{t.name:44s} {t.type:8s} {str(t.dims):24s} {t.nbytes}")
        return
    arch = g.meta.get("general.architecture")
    print("architecture:", arch, "| name:", g.meta.get("general.name"))
    for k, v in g.meta.items():
        if isinstance(v, list):
            print(f"  {k}: list of {len(v)}")
        elif k.startswith(arch + ".") or k.startswith("tokenizer.") or k.startswith("general.file"):
            s = str(v)
            print(f"  {k}: {s[:100]}")
    hist = {}
    for t in g.tensors:
        h = hist.setdefault(t.type, [0, 0, 0])
        h[0] += 1
        h[1] += t.count
        h[2] += t.nbytes
    total_w = sum(h[1] for h in hist.values())
    total_b = sum(h[2] for h in hist.values())
    print(f"tensors: {len(g.tensors)}, weights: {total_w / 1e9:.3f} B, data: {total_b / 2**30:.2f} GiB, "
          f"{total_b * 8 / total_w:.2f} bits/weight, header ends at {g.data_start}")
    for name, (n, w, b) in sorted(hist.items(), key=lambda kv: -kv[1][2]):
        print(f"  {name:8s} {n:5d} tensors  {w / 1e9:8.3f} B weights  {b / 2**30:7.2f} GiB")


if __name__ == "__main__":
    main()
