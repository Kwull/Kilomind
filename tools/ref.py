#!/usr/bin/env python3
"""Reference implementation of Qwen3 (dense and mixture-of-experts) in NumPy.

It reads a GGUF file directly and is the specification for the Pi engine:
same weights, same order of operations. With --exact it also rounds the
input of every weight matrix to 8 bits per block of 256, as the Pi engine
(and llama.cpp) does, so the two can be compared number by number.

Usage:
  ref.py chat MODEL.gguf "question" [--tokens N] [--exact] [--think]
  ref.py tokens MODEL.gguf "text"
"""
import argparse
import re
import sys

import numpy as np

sys.path.insert(0, __import__("os").path.dirname(__file__))
import gguf        # noqa: E402
import kquant      # noqa: E402

# The split rule of the Qwen tokenizer, for ASCII text (llama.cpp: LLAMA_VOCAB_PRE_TYPE_QWEN2).
SPLIT = re.compile(
    r"(?:'[sS]|'[tT]|'[rR][eE]|'[vV][eE]|'[mM]|'[lL][lL]|'[dD])"
    r"|[^\r\nA-Za-z0-9]?[A-Za-z]+|[0-9]| ?[^\sA-Za-z0-9]+[\r\n]*|\s*[\r\n]+|\s+(?!\S)|\s+")


def gpt2_byte_chars():
    """The byte <-> character table of byte-level BPE vocabularies."""
    bs = list(range(ord("!"), ord("~") + 1)) + list(range(0xA1, 0xAD)) + list(range(0xAE, 0x100))
    cs = bs[:]
    n = 0
    for b in range(256):
        if b not in bs:
            bs.append(b)
            cs.append(256 + n)
            n += 1
    return {chr(c): b for b, c in zip(bs, cs)}


class Tokenizer:
    def __init__(self, g):
        self.tokens = g.meta["tokenizer.ggml.tokens"]
        self.types = g.meta["tokenizer.ggml.token_type"]
        self.id = {t: i for i, t in enumerate(self.tokens)}
        self.rank = {}
        for r, m in enumerate(g.meta["tokenizer.ggml.merges"]):
            a, b = m.split(" ")
            self.rank[(a, b)] = r
        self.char2byte = gpt2_byte_chars()
        self.byte2char = {b: c for c, b in self.char2byte.items()}
        self.eos = g.meta.get("tokenizer.ggml.eos_token_id")

    def token_bytes(self, i):
        """Raw bytes of a normal token; control tokens give their name."""
        t = self.tokens[i]
        if self.types[i] != 1:
            return t.encode()
        return bytes(self.char2byte[c] for c in t)

    def bpe(self, piece):
        """Byte-pair encoding of one piece of text; returns token strings."""
        sym = [self.byte2char[b] for b in piece.encode()]
        while len(sym) > 1:
            best, best_i = None, -1
            for i in range(len(sym) - 1):
                r = self.rank.get((sym[i], sym[i + 1]))
                if r is not None and (best is None or r < best):
                    best, best_i = r, i
            if best is None:
                break
            a, b = sym[best_i], sym[best_i + 1]
            out, i = [], 0
            while i < len(sym):
                if i < len(sym) - 1 and sym[i] == a and sym[i + 1] == b:
                    out.append(a + b)
                    i += 2
                else:
                    out.append(sym[i])
                    i += 1
            sym = out
        return sym

    def encode(self, text):
        ids = []
        for piece in SPLIT.findall(text):
            ids += [self.id[s] for s in self.bpe(piece)]
        return ids

    def decode(self, ids):
        return b"".join(self.token_bytes(i) for i in ids).decode(errors="replace")


def fake_quant(x):
    """Round x to 8 bits per block of 256, the way the Pi engine feeds its weight kernels."""
    n = x.shape[0]
    xb = x.reshape(-1, 256)
    amax = np.abs(xb).max(axis=1, keepdims=True)
    safe = np.where(amax > 0, amax, np.float32(1)).astype(np.float32)
    iscale = (np.float32(127) / safe).astype(np.float32)
    xi = np.rint(xb * iscale).astype(np.float32)
    dx = (safe / np.float32(127)).astype(np.float32)
    return (xi * dx).reshape(n).astype(np.float32)


def round8(x):
    """x [heads, n] -> the values after rounding to 8 bits per head, and the bytes the
    engine stores: per head a float scale (largest magnitude / 127), then n signed bytes."""
    amax = np.abs(x).max(axis=1, keepdims=True).astype(np.float32)
    scale = (amax / np.float32(127)).astype(np.float32)
    inv = np.where(amax > 0, np.float32(127) / np.where(amax > 0, amax, np.float32(1)), np.float32(0)).astype(np.float32)
    q = np.rint((x * inv).astype(np.float32)).astype(np.int8)
    packed = b"".join(scale[h].astype("<f4").tobytes() + q[h].tobytes() for h in range(x.shape[0]))
    return (q.astype(np.float32) * scale).astype(np.float32), packed


class Model:
    def __init__(self, path, exact=False):
        self.g = gguf.open_gguf(path)
        m, a = self.g.meta, self.g.meta["general.architecture"]
        self.arch = a
        self.n_layer = m[a + ".block_count"]
        self.n_embd = m[a + ".embedding_length"]
        self.n_head = m[a + ".attention.head_count"]
        self.n_kv = m[a + ".attention.head_count_kv"]
        self.head_dim = m.get(a + ".attention.key_length", self.n_embd // self.n_head)
        self.eps = np.float32(m[a + ".attention.layer_norm_rms_epsilon"])
        self.rope_base = float(m.get(a + ".rope.freq_base", 10000.0))
        self.n_expert = m.get(a + ".expert_count", 0)
        self.n_used = m.get(a + ".expert_used_count", 0)
        self.exact = exact
        self.tok = Tokenizer(self.g)
        self.tied = "output.weight" not in self.g.by_name
        self.kcache = [[] for _ in range(self.n_layer)]
        self.kpacked = [[] for _ in range(self.n_layer)]    # the same as the engine stores them
        self.vpacked = [[] for _ in range(self.n_layer)]
        self.vcache = [[] for _ in range(self.n_layer)]
        self.pos = 0
        self.cache = {}
        self.cached, self.cache_limit = 0, 3 << 30
        self.experts_used = None        # set to limit the number of experts per token
        self.allowed = None             # set to a list per layer: the only experts that exist
        self.max_layers = 0             # tests: stop after this many layers (0 = all)

    # ---- weights
    def w(self, name, keep=True):
        """Float32 tensor. Matrices come as [rows, cols]; expert tensors as [expert, rows, cols]."""
        if name in self.cache:
            return self.cache[name]
        t = self.g.by_name[name]
        x = kquant.dequantize(t.type, self.g.raw(name), t.count).reshape(list(reversed(t.dims)))
        if keep or self.cached + x.nbytes <= self.cache_limit:      # big matrices only while they fit
            self.cache[name] = x
            self.cached += x.nbytes
        return x

    def rows(self, name, index):
        """One row block of a big tensor without unpacking the rest (embedding row, one expert)."""
        t = self.g.by_name[name]
        per = t.count // t.dims[-1]
        bpb, wpb = gguf.BLOCK[t.type]
        size = per // wpb * bpb
        self.g.f.seek(self.g.data_start + t.offset + index * size)
        x = kquant.dequantize(t.type, self.g.f.read(size), per)
        return x.reshape(list(reversed(t.dims[:-1])))

    def mm(self, wmat, x):
        """Weight matrix times vector. In exact mode the product is summed in
        64 bits: the Pi engine sums whole numbers inside each block, so its
        result is nearly free of rounding, and a 32-bit sum here would be the
        noisier side of the comparison."""
        if self.exact:
            return (wmat.astype(np.float64) @ fake_quant(x).astype(np.float64)).astype(np.float32)
        return (wmat @ x).astype(np.float32)

    def norm(self, x, weight):
        ms = np.mean(x.astype(np.float32) ** 2, dtype=np.float32)
        return (x * (np.float32(1) / np.sqrt(ms + self.eps)) * weight).astype(np.float32)

    def rope(self, x, pos):
        """Rotate pairs (i, i + half) of each head by pos * base^(-i / half)."""
        half = self.head_dim // 2
        freq = self.rope_base ** (-np.arange(half, dtype=np.float64) / half)
        ang = pos * freq
        c, s = np.cos(ang).astype(np.float32), np.sin(ang).astype(np.float32)
        a, b = x[:, :half], x[:, half:]
        return np.concatenate([a * c - b * s, a * s + b * c], axis=1).astype(np.float32)

    # ---- one token through the network
    def forward(self, token):
        h = self.rows("token_embd.weight", token).astype(np.float32)
        hd, nh, nkv = self.head_dim, self.n_head, self.n_kv
        for il in range(self.max_layers or self.n_layer):
            p = f"blk.{il}."
            x = self.norm(h, self.w(p + "attn_norm.weight"))
            q = self.mm(self.w(p + "attn_q.weight", keep=False), x).reshape(nh, hd)
            k = self.mm(self.w(p + "attn_k.weight", keep=False), x).reshape(nkv, hd)
            v = self.mm(self.w(p + "attn_v.weight", keep=False), x).reshape(nkv, hd)
            qn, kn = self.w(p + "attn_q_norm.weight"), self.w(p + "attn_k_norm.weight")
            q = np.stack([self.norm(q[i], qn) for i in range(nh)])
            k = np.stack([self.norm(k[i], kn) for i in range(nkv)])
            q, k = self.rope(q, self.pos), self.rope(k, self.pos)
            if self.exact:              # the engine keeps keys and values in 8 bits per head
                k, kp = round8(k)
                v, vp = round8(v)
                self.kpacked[il].append(kp)
                self.vpacked[il].append(vp)
            self.kcache[il].append(k)
            self.vcache[il].append(v)
            kk = np.stack(self.kcache[il])                 # [t, nkv, hd]
            vv = np.stack(self.vcache[il])
            out = np.empty((nh, hd), dtype=np.float32)
            rep = nh // nkv
            for i in range(nh):
                s = (kk[:, i // rep, :] @ q[i]) * np.float32(1.0 / np.sqrt(hd))
                s = np.exp(s - s.max())
                s = (s / s.sum()).astype(np.float32)
                out[i] = s @ vv[:, i // rep, :]
            h = h + self.mm(self.w(p + "attn_output.weight", keep=False), out.reshape(-1))

            x = self.norm(h, self.w(p + "ffn_norm.weight"))
            if self.n_expert:
                logits = (self.w(p + "ffn_gate_inp.weight") @ x).astype(np.float32)
                if self.allowed is not None:
                    gone = np.ones(len(logits), dtype=bool)
                    gone[self.allowed[il]] = False
                    logits[gone] = -np.inf
                pr = np.exp(logits - logits.max())
                pr = pr / pr.sum()
                used = self.experts_used or self.n_used
                top = np.argsort(-pr, kind="stable")[:used]
                wts = (pr[top] / pr[top].sum()).astype(np.float32)
                y = np.zeros(self.n_embd, dtype=np.float32)
                for e, we in zip(top, wts):
                    g = self.mm(self.rows(p + "ffn_gate_exps.weight", int(e)), x)
                    u = self.mm(self.rows(p + "ffn_up_exps.weight", int(e)), x)
                    act = (g / (np.float32(1) + np.exp(-g))) * u
                    y += we * self.mm(self.rows(p + "ffn_down_exps.weight", int(e)), act.astype(np.float32))
                h = h + y
            else:
                g = self.mm(self.w(p + "ffn_gate.weight", keep=False), x)
                u = self.mm(self.w(p + "ffn_up.weight", keep=False), x)
                act = ((g / (np.float32(1) + np.exp(-g))) * u).astype(np.float32)
                h = h + self.mm(self.w(p + "ffn_down.weight", keep=False), act)
        self.pos += 1
        self.last_h = h
        self.last_hidden = self.norm(h, self.w("output_norm.weight"))
        return self.last_hidden

    def logits(self, hidden=None, rows=None):
        """Scores for all tokens, or for the given token ids only. The output
        matrix is read and unpacked in pieces, so the big models fit in RAM."""
        hidden = self.last_hidden if hidden is None else hidden
        t = self.g.by_name["token_embd.weight" if self.tied else "output.weight"]
        cols, n_rows = t.dims[0], t.dims[1]
        rows = list(range(n_rows)) if rows is None else list(rows)
        bpb, wpb = gguf.BLOCK[t.type]
        row_bytes = cols // wpb * bpb
        x = fake_quant(hidden).astype(np.float64) if self.exact else hidden
        out = np.empty(len(rows), dtype=np.float32)
        i = 0
        while i < len(rows):
            j = i
            while j + 1 < len(rows) and rows[j + 1] == rows[j] + 1 and j - i < 4095:
                j += 1
            self.g.f.seek(self.g.data_start + t.offset + rows[i] * row_bytes)
            n = j - i + 1
            wmat = kquant.dequantize(t.type, self.g.f.read(n * row_bytes), n * cols).reshape(n, cols)
            out[i:j + 1] = (wmat.astype(np.float64) @ x) if self.exact else (wmat @ x)
            i = j + 1
        return out


def chat_prompt(tok, user, system="You are a helpful assistant. Answer briefly.", think=False, base_model=True):
    """Token ids of a ChatML prompt that ends where the assistant's answer starts."""
    ims, ime, nl = tok.id["<|im_start|>"], tok.id["<|im_end|>"], tok.encode("\n")
    ids = [ims] + tok.encode("system\n" + system) + [ime] + nl
    ids += [ims] + tok.encode("user\n" + user) + [ime] + nl
    ids += [ims] + tok.encode("assistant\n")
    if base_model and not think:        # Qwen3 base models think unless the prompt closes the block
        ids += [tok.id["<think>"]] + tok.encode("\n\n") + [tok.id["</think>"]] + tok.encode("\n\n")
    return ids


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("cmd", choices=["chat", "tokens"])
    ap.add_argument("model")
    ap.add_argument("text")
    ap.add_argument("--tokens", type=int, default=24)
    ap.add_argument("--exact", action="store_true")
    ap.add_argument("--think", action="store_true")
    ap.add_argument("--experts", type=int, default=0)
    a = ap.parse_args()

    m = Model(a.model, exact=a.exact)
    if a.experts:
        m.experts_used = a.experts
    if a.cmd == "tokens":
        ids = m.tok.encode(a.text)
        print(ids)
        print([m.tok.decode([i]) for i in ids])
        return
    base = "<think>" in m.tok.id and "Instruct" not in str(m.g.meta.get("general.name", ""))
    ids = chat_prompt(m.tok, a.text, think=a.think, base_model=base)
    print("prompt tokens:", len(ids), file=sys.stderr)
    for t in ids:
        m.forward(t)
    out = []
    for _ in range(a.tokens):
        nxt = int(np.argmax(m.logits()))
        if nxt == m.tok.eos or m.tok.tokens[nxt] == "<|im_end|>":
            break
        out.append(nxt)
        sys.stdout.write(m.tok.decode([nxt]))
        sys.stdout.flush()
        m.forward(nxt)
    print()
    print("ids:", out, file=sys.stderr)


if __name__ == "__main__":
    main()
