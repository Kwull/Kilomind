#!/usr/bin/env python3
"""Convert a Qwen3 GGUF file into the flat model file the Pi program reads.

What it changes: the order and packing of the data. What it does not change:
the weight values. Every quantized weight keeps the value it has in the GGUF
file (see tools/kquant.py); nothing is quantized again.

  - The vocabulary is cut down to tokens made of printable ASCII and newline,
    plus the control tokens the chat needs. That shrinks the output layer and
    the token tables several times.
  - Each matrix is stored in the order the kernels read it: per row, per block
    of 256 weights, with the codes of four sub-blocks interleaved so that one
    NEON dot-product register holds one sub-block per lane.
  - Everything that would otherwise be code or tables in the Pi program is
    stored here: token strings, the merge table of the tokenizer, the rotation
    table for positions, the fixed parts of the chat prompt.

File layout: see docs/model-format.md.

Usage:
  convert.py MODEL.gguf OUT.p5m [--ctx 2048] [--system "text"] [--no-trim]
             [--stats STATS.json [--keep-experts N]] [--experts N]

With --stats (made by tools/seqeval.py) the experts of every layer are stored
most used first, so the Pi reads the ones it will need most before the others.
--keep-experts N leaves out all but the N most used experts of each layer.
"""
import argparse
import json
import os
import struct
import sys
import zlib

import numpy as np

sys.path.insert(0, os.path.dirname(__file__))
import gguf        # noqa: E402
import kquant      # noqa: E402
import ref         # noqa: E402

MAGIC = 0x334C3550          # "P5L3": changes whenever old programs could not read the file
VERSION = 3
T2, T3, T4N, T8, TF32 = 2, 3, 4, 8, 32
SB_BYTES = {T2: 84, T3: 114, T4N: 146, T8: 296}
TYPE_MAP = {"Q2_K": T2, "Q3_K": T3, "Q4_K": T8, "Q5_K": T8, "Q6_K": T8, "IQ4_XS": T4N}
HEADER_SIZE = 4096
LAYER_REC = 256
CHUNK_BLOCKS = 1 << 16      # blocks of 256 weights handled at a time


def interleave(code):
    """[nb, 256] codes in file order -> [nb, 4 groups, 4 slots, 16 bytes].
    Slot k, byte 4j+t holds weight 16j + 4k + t of the group: lane j of the
    dot-product register then sums sub-block j."""
    nb = code.shape[0]
    c = code.reshape(nb, 4, 4, 4, 4)            # group, j, k, t
    return c.transpose(0, 1, 3, 2, 4).reshape(nb, 4, 4, 16)


def pack_blocks(etype, code, scale, minv, d, dmin):
    """Bytes of nb super-blocks in the engine's format."""
    nb = code.shape[0]
    c = interleave(code)
    if etype == T8:
        out = np.zeros((nb, 296), dtype=np.uint8)
        out[:, 0:4] = d.astype("<f4").view(np.uint8).reshape(nb, 4)
        out[:, 4:8] = dmin.astype("<f4").view(np.uint8).reshape(nb, 4)
        assert scale.min() >= -128 and scale.max() <= 127 and minv.min() >= -128 and minv.max() <= 127
        assert code.min() >= -128 and code.max() <= 127
        out[:, 8:24] = scale.astype(np.int8).view(np.uint8)
        out[:, 24:40] = minv.astype(np.int8).view(np.uint8)
        out[:, 40:296] = c.reshape(nb, 256).astype(np.int8).view(np.uint8)
        return out
    if etype == T4N:
        # 4-bit numbers of the IQ4 value table (the kernel looks the values up again)
        idx = np.searchsorted(kquant.KVALUES_IQ4NL, c).astype(np.uint8)
        assert (kquant.KVALUES_IQ4NL[idx] == c).all() and minv.max() == 0 and minv.min() == 0
        assert scale.min() >= -128 and scale.max() <= 127
        out = np.zeros((nb, 146), dtype=np.uint8)
        out[:, 0:2] = d.astype("<f2").view(np.uint8).reshape(nb, 2)
        out[:, 2:18] = scale.astype(np.int8).view(np.uint8)
        a_bytes = idx[:, :, 0, :] | (idx[:, :, 1, :] << 4)
        b_bytes = idx[:, :, 2, :] | (idx[:, :, 3, :] << 4)
        out[:, 18:146] = np.concatenate([a_bytes, b_bytes], axis=2).reshape(nb, 128)
        return out
    low = np.zeros((nb, 4, 16), dtype=np.uint8)
    for k in range(4):
        low |= ((c[:, :, k, :] & 3) << (2 * k)).astype(np.uint8)
    if etype == T2:
        assert code.min() >= 0 and code.max() <= 3 and scale.min() >= 0 and scale.max() <= 15
        assert minv.min() >= 0 and minv.max() <= 15
        out = np.zeros((nb, 84), dtype=np.uint8)
        out[:, 0:2] = d.astype("<f2").view(np.uint8).reshape(nb, 2)
        out[:, 2:4] = dmin.astype("<f2").view(np.uint8).reshape(nb, 2)
        out[:, 4:20] = (scale | (minv << 4)).astype(np.uint8)
        out[:, 20:84] = low.reshape(nb, 64)
        return out
    if etype == T3:
        assert code.min() >= 0 and code.max() <= 7 and scale.min() >= -32 and scale.max() <= 31
        nib = np.zeros((nb, 4, 16), dtype=np.uint8)
        for k in range(4):
            nib |= (((c[:, :, k, :] >> 2) & 1) << k).astype(np.uint8)
        high = (nib[:, :, 0::2] | (nib[:, :, 1::2] << 4)).astype(np.uint8)          # [nb, 4, 8]
        out = np.zeros((nb, 114), dtype=np.uint8)
        out[:, 0:2] = d.astype("<f2").view(np.uint8).reshape(nb, 2)
        out[:, 2:18] = scale.astype(np.int8).view(np.uint8)
        out[:, 18:114] = np.concatenate([low, high], axis=2).reshape(nb, 96)
        return out
    raise ValueError(etype)


class Writer:
    """Writes the model file, optionally at an offset inside a bigger file
    (the SD card image). All positions it reports are relative to the model's start."""

    def __init__(self, path, base=0):
        self.f = open(path, "r+b" if (base and os.path.exists(path)) else "wb+")
        self.base = base
        self.f.seek(base)
        self.f.write(bytes(HEADER_SIZE))
        self.tap = None                 # running CRC-32 of the expert being written

    def tell(self):
        return self.f.tell() - self.base

    def align(self, n=64):
        pad = -self.tell() % n
        if pad:
            self.write(bytes(pad))
        return self.tell()

    def write(self, data):
        data = bytes(data) if not isinstance(data, (bytes, bytearray)) else data
        if self.tap is not None:
            self.tap = zlib.crc32(data, self.tap)
        self.f.write(data)


def convert_matrix(g, w, name, rows_sel=None, expert=None):
    """Write one matrix (or one expert of an expert tensor). Returns its descriptor
    (offset, rows, cols, type, bytes per row)."""
    t = g.by_name[name]
    cols = t.dims[0]
    rows = t.dims[1]
    bpb, wpb = gguf.BLOCK[t.type]
    per_matrix = rows * cols // wpb * bpb
    base = g.data_start + t.offset + (expert or 0) * per_matrix
    off = w.align(64)
    if t.type in ("F32", "F16", "BF16"):
        g.f.seek(base)
        x = kquant.dequantize(t.type, g.f.read(per_matrix), rows * cols).reshape(rows, cols)
        if rows_sel is not None:
            x = x[rows_sel]
        w.write(x.astype("<f4").tobytes())
        return off, x.shape[0], cols, TF32, cols * 4
    etype = TYPE_MAP[t.type]
    nb_row = cols // 256
    assert cols % 256 == 0, name
    row_list = range(rows) if rows_sel is None else rows_sel
    n_out = len(row_list)
    if rows_sel is None:
        g.f.seek(base)
        left = rows * nb_row
        while left:
            n = min(left, CHUNK_BLOCKS)
            w.write(pack_blocks(etype, *kquant.unpack(t.type, g.f.read(n * bpb))).tobytes())
            left -= n
    else:
        # selected rows only (vocabulary cut): read runs of consecutive rows
        sel = np.asarray(rows_sel)
        i = 0
        while i < len(sel):
            j = i
            while j + 1 < len(sel) and sel[j + 1] == sel[j] + 1 and (j - i + 1) * nb_row < CHUNK_BLOCKS:
                j += 1
            g.f.seek(base + int(sel[i]) * nb_row * bpb)
            data = g.f.read((j - i + 1) * nb_row * bpb)
            w.write(pack_blocks(etype, *kquant.unpack(t.type, data)).tobytes())
            i = j + 1
    return off, n_out, cols, etype, nb_row * SB_BYTES[etype]


def desc_bytes(d):
    off, rows, cols, etype, row_bytes = d
    return struct.pack("<QIIII", off, rows, cols, etype, row_bytes)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("gguf")
    ap.add_argument("out")
    ap.add_argument("--ctx", type=int, default=2048, help="longest chat in tokens")
    ap.add_argument("--system", default="You are a helpful assistant. Answer briefly.")
    ap.add_argument("--no-trim", action="store_true", help="keep the whole vocabulary")
    ap.add_argument("--layers", type=int, default=0, help="only the first N layers (tests)")
    ap.add_argument("--experts", type=int, default=0, help="experts used per token (default: the model's own number)")
    ap.add_argument("--stats", help="expert usage from tools/seqeval.py: store the most used experts first")
    ap.add_argument("--keep-experts", type=int, default=0, help="keep only the N most used experts of each layer (needs --stats)")
    ap.add_argument("--experts-at", type=lambda v: int(v, 0), default=0,
                    help="file position at which the experts start (leaves a gap behind the shared part). "
                         "For boards whose RAM is not one piece: the Pi 4 build maps the shared part and the "
                         "experts into different pieces of RAM, see docs/architecture.md")
    ap.add_argument("--no-start-state", action="store_true",
                    help="do not store the system prompt's key/value cache (the Pi then computes it at every start)")
    ap.add_argument("--offset", type=lambda v: int(v, 0), default=0,
                    help="write the model at this byte position inside OUT (an SD card image)")
    a = ap.parse_args()

    g = gguf.open_gguf(a.gguf)
    m, arch = g.meta, g.meta["general.architecture"]
    tok = ref.Tokenizer(g)
    n_layer = a.layers or m[arch + ".block_count"]
    n_embd = m[arch + ".embedding_length"]
    n_head = m[arch + ".attention.head_count"]
    n_kv = m[arch + ".attention.head_count_kv"]
    head_dim = m.get(arch + ".attention.key_length", n_embd // n_head)
    eps = m[arch + ".attention.layer_norm_rms_epsilon"]
    rope_base = float(m.get(arch + ".rope.freq_base", 10000.0))
    n_expert = m.get(arch + ".expert_count", 0)
    n_used = m.get(arch + ".expert_used_count", 0)
    if a.experts:
        n_used = min(n_used, a.experts)
    moe = n_expert > 0
    n_exp = n_expert if moe else 1
    order = [list(range(n_exp)) for _ in range(n_layer)]        # slot -> expert of the GGUF file
    if a.stats:
        st = json.load(open(a.stats))
        order = [list(o) for o in st["order"][:n_layer]]
        assert len(order) == n_layer and all(sorted(o) == list(range(n_expert)) for o in order), "stats do not fit the model"
    if a.keep_experts:
        if not a.stats:
            sys.exit("--keep-experts needs --stats")
        n_exp = min(n_exp, a.keep_experts)
        order = [o[:n_exp] for o in order]
        n_used = min(n_used, n_exp)
    tied = "output.weight" not in g.by_name
    name = str(m.get("general.name", ""))
    base_model = "<think>" in tok.id and "Instruct" not in name

    # ---- vocabulary
    specials = ["<|im_start|>", "<|im_end|>", "<|endoftext|>"] + (["<think>", "</think>"] if base_model else [])
    keep = []
    for i, t in enumerate(tok.tokens):
        if t in specials:
            keep.append(i)
        elif tok.types[i] == 1:
            b = tok.token_bytes(i)
            if a.no_trim or all(c == 10 or 32 <= c <= 126 for c in b):
                keep.append(i)
    new_id = {old: new for new, old in enumerate(keep)}
    n_vocab = len(keep)
    print(f"vocabulary: {n_vocab} of {len(tok.tokens)} tokens kept")

    def remap(ids):
        return [new_id[i] for i in ids]

    w = Writer(a.out, a.offset)

    # ---- token strings (for output) and merge table (for input)
    off_tokens = w.align()
    blob = bytearray()
    offs = []
    for old in keep:
        offs.append(len(blob))
        blob += b"" if tok.tokens[old] in specials else tok.token_bytes(old)
    offs.append(len(blob))
    w.write(np.asarray(offs, dtype="<u4").tobytes())
    w.write(blob)

    merges = []
    for (x, y), rank in tok.rank.items():
        ix, iy, ixy = tok.id.get(x), tok.id.get(y), tok.id.get(x + y)
        if ix in new_id and iy in new_id and ixy in new_id:
            merges.append((new_id[ix], new_id[iy], rank, new_id[ixy]))
    size = 1
    while size < 2 * len(merges):
        size *= 2
    table = np.full((size, 4), 0xFFFFFFFF, dtype="<u4")
    for left, right, rank, merged in merges:
        h = ((left * 0x9E3779B1 + right * 0x85EBCA6B) & 0xFFFFFFFF) >> 7 & (size - 1)
        while table[h, 0] != 0xFFFFFFFF:
            h = (h + 1) & (size - 1)
        table[h] = (left, right, rank, merged)
    off_merge = w.align()
    w.write(table.tobytes())
    byte_tok = np.full(128, 0xFFFFFFFF, dtype="<u4")
    for c in list(range(32, 127)) + [10]:
        t = tok.byte2char[c]
        if t in tok.id and tok.id[t] in new_id:
            byte_tok[c] = new_id[tok.id[t]]
    off_bytetok = w.align()
    w.write(byte_tok.tobytes())
    print(f"merge table: {len(merges)} merges in {size} slots")

    # ---- fixed prompt parts
    ims, ime = tok.id["<|im_start|>"], tok.id["<|im_end|>"]
    nl = tok.encode("\n")
    p_sys = [ims] + tok.encode("system\n" + a.system) + [ime] + nl + [ims] + tok.encode("user\n")
    p_asst = [ime] + nl + [ims] + tok.encode("assistant\n")
    if base_model:
        p_asst += [tok.id["<think>"]] + tok.encode("\n\n") + [tok.id["</think>"]] + tok.encode("\n\n")
    p_next = [ime] + nl + [ims] + tok.encode("user\n")
    off_prompt = w.align()
    for lst in (p_sys, p_asst, p_next):
        w.write(struct.pack("<I", len(lst)) + np.asarray(remap(lst), dtype="<u4").tobytes())

    # ---- rotation table: per position, cos then sin of pos * base^(-i/half)
    half = head_dim // 2
    freq = rope_base ** (-np.arange(half, dtype=np.float64) / half)
    ang = np.arange(a.ctx, dtype=np.float64)[:, None] * freq[None, :]
    off_rope = w.align()
    w.write(np.concatenate([np.cos(ang), np.sin(ang)], axis=1).astype("<f4").tobytes())

    # ---- layers
    def f32(name):
        t = g.by_name[name]
        off = w.align()
        w.write(kquant.dequantize(t.type, g.raw(name), t.count).astype("<f4").tobytes())
        return off

    # Shared part first: everything every token needs. The experts follow at the end of the
    # file, so the Pi can start after reading the shared part and fetch experts as it goes.
    layers = []
    for il in range(n_layer):
        p = f"blk.{il}."
        rec = {
            "attn_norm": f32(p + "attn_norm.weight"),
            "q_norm": f32(p + "attn_q_norm.weight"),
            "k_norm": f32(p + "attn_k_norm.weight"),
            "ffn_norm": f32(p + "ffn_norm.weight"),
            "q": convert_matrix(g, w, p + "attn_q.weight"),
            "k": convert_matrix(g, w, p + "attn_k.weight"),
            "v": convert_matrix(g, w, p + "attn_v.weight"),
            "o": convert_matrix(g, w, p + "attn_output.weight"),
            "router": convert_matrix(g, w, p + "ffn_gate_inp.weight", rows_sel=order[il])[0] if moe else 0,
            "stride": 0,
            "esize": 0,
        }
        layers.append(rec)
    off_outnorm = f32("output_norm.weight")
    head = convert_matrix(g, w, "token_embd.weight" if tied else "output.weight", rows_sel=keep)
    # The embedding table stays quantized: the program unpacks one row per token with the same
    # kernel it uses for matrix products. Models with tied weights use the output matrix for it.
    embd = head if tied else convert_matrix(g, w, "token_embd.weight", rows_sel=keep)
    if embd[3] == TF32:
        sys.exit("float embedding tables are not supported")

    # ---- start state: the key/value cache after the system prompt, so the Pi does not have
    # to run the prompt (and read the experts it needs from the card) before the first input.
    # Computed by the reference with the engine's arithmetic. Per layer: keys of all prompt
    # positions, then values.
    off_start = 0
    if not a.no_start_state:
        rm = ref.Model(a.gguf, exact=True)
        rm.max_layers = n_layer
        if moe:
            rm.experts_used = n_used
            if a.keep_experts:
                rm.allowed = order
        for i, t in enumerate(p_sys):
            rm.forward(t)
            print(f"start state: prompt token {i + 1}/{len(p_sys)}", flush=True)
        off_start = w.align()
        for il in range(n_layer):
            w.write(b"".join(rm.kpacked[il]))
            w.write(b"".join(rm.vpacked[il]))
        del rm
    off_layers = w.align()
    w.write(bytes(LAYER_REC * n_layer))             # filled in below
    off_ecrc = w.align()
    w.write(bytes(4 * n_layer * n_exp))             # one CRC-32 per expert, filled in below
    shared = w.align(512)
    print(f"shared part: {shared / 2**20:.1f} MiB", flush=True)
    if a.experts_at:
        if shared > a.experts_at:
            sys.exit(f"the shared part ({shared} bytes) does not fit in front of --experts-at")
        w.f.seek(a.offset + a.experts_at)

    # Experts: slot 0 of every layer, then slot 1 of every layer, and so on. With usage
    # statistics slot 0 is a layer's most used expert, so the file order is also the order
    # of importance. Within a layer the slots are a fixed step apart.
    ecrc = [0] * (n_layer * n_exp)
    n_ff = 0
    starts = []
    for slot in range(n_exp):
        for il, rec in enumerate(layers):
            p = f"blk.{il}."
            e = order[il][slot]
            start = w.align()
            w.tap = 0
            if moe:
                gd = convert_matrix(g, w, p + "ffn_gate_exps.weight", expert=e)
                ud = convert_matrix(g, w, p + "ffn_up_exps.weight", expert=e)
                dd = convert_matrix(g, w, p + "ffn_down_exps.weight", expert=e)
            else:
                gd = convert_matrix(g, w, p + "ffn_gate.weight")
                ud = convert_matrix(g, w, p + "ffn_up.weight")
                dd = convert_matrix(g, w, p + "ffn_down.weight")
            w.align()
            ecrc[il * n_exp + slot] = w.tap
            w.tap = None
            if slot == 0:
                starts.append(start)
                rec["gate"], rec["up"], rec["down"] = gd, ud, dd
                rec["esize"] = w.tell() - start         # bytes of one expert of this layer
                n_ff = gd[1]
            else:
                assert start == starts[il] + slot * rec["stride"] and w.tell() - start == rec["esize"]
        if slot == 0:
            for rec in layers:
                rec["stride"] = w.tell() - starts[0]    # bytes of one slot of all layers: the step to the next slot
        if slot % 8 == 7 or slot == n_exp - 1:
            print(f"experts: slot {slot + 1}/{n_exp} of all layers, {w.tell() / 2**20:.0f} MiB", flush=True)
    w.align(512)
    size = w.tell()

    w.f.seek(a.offset + off_layers)
    for r in layers:
        b = struct.pack("<QQQQQQ", r["attn_norm"], r["q_norm"], r["k_norm"], r["ffn_norm"], r["router"], r["stride"])
        for key in ("q", "k", "v", "o", "gate", "up", "down"):
            b += desc_bytes(r[key])
        b += struct.pack("<Q", r["esize"])
        w.f.write(b.ljust(LAYER_REC, b"\0"))
    w.f.seek(a.offset + off_ecrc)
    w.f.write(np.asarray(ecrc, dtype="<u4").tobytes())
    w.f.flush()
    w.f.seek(a.offset + HEADER_SIZE)                # CRC-32 of the shared part behind the header
    crc, left = 0, shared - HEADER_SIZE
    while left:
        chunk = w.f.read(min(left, 1 << 24))
        crc = zlib.crc32(chunk, crc)
        left -= len(chunk)
    w.crc = crc

    hdr = struct.pack("<IIQII", MAGIC, VERSION, size, w.crc, 1 if base_model else 0)
    hdr += struct.pack("<IIIIIIIIII", n_layer, n_embd, n_head, n_kv, head_dim, n_ff,
                       n_exp, n_used if moe else 1, n_vocab, a.ctx)
    hdr += struct.pack("<ff", eps, 1.0 / np.sqrt(head_dim))
    hdr += struct.pack("<QQQQ", off_start, off_rope, off_layers, off_outnorm)
    hdr += desc_bytes(head)
    hdr += struct.pack("<QQII", off_tokens, off_merge, len(table) - 1, 0)
    hdr += struct.pack("<QQ", off_bytetok, off_prompt)
    hdr += struct.pack("<III", new_id[m.get("tokenizer.ggml.eos_token_id", ime)], new_id[ime], new_id[tok.id["<|endoftext|>"]])
    hdr = hdr.ljust(192, b"\0") + name.encode("ascii", "replace")[:63]
    hdr = hdr.ljust(256, b"\0") + desc_bytes(embd)
    hdr += struct.pack("<QQ", shared, off_ecrc)
    w.f.seek(a.offset)
    w.f.write(hdr.ljust(HEADER_SIZE, b"\0"))
    end = a.offset + size
    w.f.truncate(end + (-end % (2 << 20)))      # whole 2 MiB units: the emulator maps the file as memory
    w.f.close()

    side = {
        "source": os.path.basename(a.gguf), "keep": keep, "n_vocab": n_vocab, "ctx": a.ctx,
        "p_sys": remap(p_sys), "p_asst": remap(p_asst), "p_next": remap(p_next),
        "system": a.system, "base_model": base_model, "layers": n_layer, "size": size, "crc32": w.crc,
        "offset": a.offset, "n_expert": n_exp, "n_used": n_used if moe else 1,
        "expert_order": order if (a.stats and moe) else None,
    }
    json.dump(side, open(a.out + ".json", "w"))
    print(f"{a.out}: {size / 2**20:.1f} MiB, crc32 {w.crc:08x}")


if __name__ == "__main__":
    main()
