#!/usr/bin/env python3
"""Whole token sequences through a Qwen3 GGUF model at once, in NumPy.

ref.py follows the Pi engine token by token and needs about 25 s per token for
the 30B model. This tool answers questions that need thousands of tokens:

  - which experts English chat text uses, and how often (stats),
  - what a smaller variant of the model costs in quality (eval): fewer experts
    per token, experts removed, key/value cache in 8 bits.

It runs teacher-forced: the text is given, the model's prediction for every
next token of the answers is compared with the text and with the predictions
of the unchanged model. The weights of a layer are unpacked once and used for
all sequences and all variants.

Usage:
  seqeval.py check MODEL.gguf [--layers N]
  seqeval.py stats MODEL.gguf --text DIR --tokens 12000 --out stats.json
  seqeval.py eval  MODEL.gguf --text DIR --tokens 5000 --stats stats.json \
                   --variants base,k6,p64,p64k6,kv8 --out eval.json

Variant names: base = the model as it is. kN = N experts per token. pN = only
the N most used experts of each layer exist. kv8 = key/value cache rounded to
8 bits. Parts combine: p64k6kv8.
"""
import argparse
import json
import os
import random
import re
import sys
import time

import numpy as np

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import gguf        # noqa: E402
import kquant      # noqa: E402
import ref         # noqa: E402

SYSTEM = "You are a helpful assistant. Answer briefly."
MAX_SEQ = 384               # tokens per sequence
LOGIT_CHUNK = 256           # positions scored at a time


def log(*a):
    print(time.strftime("%H:%M:%S"), *a, file=sys.stderr, flush=True)


def rms(x, w, eps):
    ms = np.mean(x * x, axis=-1, keepdims=True, dtype=np.float32)
    return (x * (np.float32(1) / np.sqrt(ms + eps)) * w).astype(np.float32, copy=False)


def round8(x):
    """Each vector (last axis) rounded to 8 bits with its own scale."""
    amax = np.abs(x).max(axis=-1, keepdims=True)
    s = np.where(amax > 0, amax, np.float32(1)) / np.float32(127)
    return (np.rint(x / s) * s).astype(np.float32)


class Variant:
    def __init__(self, name, n_used, order):
        self.name = name
        m = re.fullmatch(r"(?:base)?(?:p(\d+))?(?:k(\d+))?(kv8)?", name)
        if not m or not name:
            sys.exit(f"bad variant name: {name}")
        self.keep_n = int(m.group(1)) if m.group(1) else 0
        self.k = int(m.group(2)) if m.group(2) else n_used
        self.kv8 = bool(m.group(3))
        self.allowed = None
        if self.keep_n:
            if order is None:
                sys.exit(f"variant {name} needs --stats")
            self.allowed = [np.asarray(o[:self.keep_n]) for o in order]
        self.h = None


class Net:
    def __init__(self, path, layers=0):
        self.g = gguf.open_gguf(path)
        m, a = self.g.meta, self.g.meta["general.architecture"]
        self.n_layer = layers or m[a + ".block_count"]
        self.n_embd = m[a + ".embedding_length"]
        self.n_head = m[a + ".attention.head_count"]
        self.n_kv = m[a + ".attention.head_count_kv"]
        self.head_dim = m.get(a + ".attention.key_length", self.n_embd // self.n_head)
        self.eps = np.float32(m[a + ".attention.layer_norm_rms_epsilon"])
        self.rope_base = float(m.get(a + ".rope.freq_base", 10000.0))
        self.n_expert = m.get(a + ".expert_count", 0)
        self.n_used = m.get(a + ".expert_used_count", 0)
        self.tok = ref.Tokenizer(self.g)
        self.tied = "output.weight" not in self.g.by_name
        self.name = str(m.get("general.name", ""))
        self.base_model = "<think>" in self.tok.id and "Instruct" not in self.name

    # ---- weights
    def deq(self, name):
        t = self.g.by_name[name]
        return kquant.dequantize(t.type, self.g.raw(name), t.count).reshape(list(reversed(t.dims)))

    def deq_rows(self, name, rows, out=None):
        """Rows of a matrix (sorted row numbers), unpacked in runs of neighbours."""
        t = self.g.by_name[name]
        cols = t.dims[0]
        bpb, wpb = gguf.BLOCK[t.type]
        row_bytes = cols // wpb * bpb
        rows = np.asarray(rows)
        if out is None:
            out = np.empty((len(rows), cols), dtype=np.float32)
        i = 0
        while i < len(rows):
            j = i
            while j + 1 < len(rows) and rows[j + 1] == rows[j] + 1 and j - i < 4095:
                j += 1
            n = j - i + 1
            self.g.f.seek(self.g.data_start + t.offset + int(rows[i]) * row_bytes)
            out[i:j + 1] = kquant.dequantize(t.type, self.g.f.read(n * row_bytes), n * cols).reshape(n, cols)
            i = j + 1
        return out

    def expert_reader(self, name):
        """Raw data of an expert tensor; returns a function expert -> float matrix."""
        t = self.g.by_name[name]
        raw = self.g.raw(name)
        per = t.count // t.dims[-1]
        bpb, wpb = gguf.BLOCK[t.type]
        size = per // wpb * bpb
        shape = list(reversed(t.dims[:-1]))
        return lambda e: kquant.dequantize(t.type, raw[e * size:(e + 1) * size], per).reshape(shape)

    def keep_list(self):
        """Token ids of the English vocabulary, the same rule as the converter."""
        tok = self.tok
        specials = ["<|im_start|>", "<|im_end|>", "<|endoftext|>"] + (["<think>", "</think>"] if self.base_model else [])
        keep = []
        for i, t in enumerate(tok.tokens):
            if t in specials:
                keep.append(i)
            elif tok.types[i] == 1 and all(c == 10 or 32 <= c <= 126 for c in tok.token_bytes(i)):
                keep.append(i)
        return keep

    # ---- the network
    def run(self, ids, ranges, variants, stat_mask=None, hidden_only=False):
        """ids: all tokens, sequences one after another; ranges: (start, end) of each.
        Sets v.h (hidden state after the last layer, normed) for every variant.
        Returns expert statistics of variants[0] over stat_mask: (count, mass) [layer, expert]."""
        n, d = len(ids), self.n_embd
        nh, nkv, hd = self.n_head, self.n_kv, self.head_dim
        rep = nh // nkv
        ids = np.asarray(ids)
        pos = np.concatenate([np.arange(b - a) for a, b in ranges])
        half = hd // 2
        freq = self.rope_base ** (-np.arange(half, dtype=np.float64) / half)
        ang = pos[:, None] * freq[None, :]
        cos, sin = np.cos(ang).astype(np.float32)[:, None, :], np.sin(ang).astype(np.float32)[:, None, :]

        def rope(x):
            a, b = x[:, :, :half], x[:, :, half:]
            return np.concatenate([a * cos - b * sin, a * sin + b * cos], axis=2)

        uniq, inv = np.unique(ids, return_inverse=True)
        h0 = self.deq_rows("token_embd.weight", uniq)[inv]
        for v in variants:
            v.h = h0.copy()
        del h0
        ne = max(self.n_expert, 1)
        count = np.zeros((self.n_layer, ne), dtype=np.int64)
        mass = np.zeros((self.n_layer, ne), dtype=np.float64)
        scale = np.float32(1.0 / np.sqrt(hd))
        masks = {}
        t_start = time.time()

        for il in range(self.n_layer):
            p = f"blk.{il}."
            an, fn = self.deq(p + "attn_norm.weight"), self.deq(p + "ffn_norm.weight")
            qn, kn = self.deq(p + "attn_q_norm.weight"), self.deq(p + "attn_k_norm.weight")
            wq, wk = self.deq(p + "attn_q.weight"), self.deq(p + "attn_k.weight")
            wv, wo = self.deq(p + "attn_v.weight"), self.deq(p + "attn_output.weight")
            for v in variants:
                x = rms(v.h, an, self.eps)
                q = rope(rms((x @ wq.T).reshape(n, nh, hd), qn, self.eps))
                k = rope(rms((x @ wk.T).reshape(n, nkv, hd), kn, self.eps))
                val = (x @ wv.T).reshape(n, nkv, hd)
                if v.kv8:
                    k, val = round8(k), round8(val)
                out = np.empty((n, nh, hd), dtype=np.float32)
                for a, b in ranges:
                    t = b - a
                    if t not in masks:
                        masks[t] = np.triu(np.full((t, t), -np.inf, dtype=np.float32), 1)[:, None, :]
                    for gi in range(nkv):
                        qg = q[a:b, gi * rep:(gi + 1) * rep]
                        s = (qg.reshape(t * rep, hd) @ k[a:b, gi].T).reshape(t, rep, t) * scale
                        s += masks[t]
                        s -= s.max(axis=2, keepdims=True)
                        np.exp(s, out=s)
                        s /= s.sum(axis=2, keepdims=True)
                        out[a:b, gi * rep:(gi + 1) * rep] = (s.reshape(t * rep, t) @ val[a:b, gi]).reshape(t, rep, hd)
                v.h += out.reshape(n, nh * hd) @ wo.T
                del q, k, val, out, x
            del wq, wk, wv, wo

            if not self.n_expert:
                wg, wu, wd = self.deq(p + "ffn_gate.weight"), self.deq(p + "ffn_up.weight"), self.deq(p + "ffn_down.weight")
                for v in variants:
                    x = rms(v.h, fn, self.eps)
                    g = x @ wg.T
                    with np.errstate(over="ignore"):
                        act = g / (np.float32(1) + np.exp(-g)) * (x @ wu.T)
                    v.h += act @ wd.T
                continue

            wr = self.deq(p + "ffn_gate_inp.weight")
            plan = []
            need = np.zeros(ne, dtype=bool)
            for vi, v in enumerate(variants):
                x = rms(v.h, fn, self.eps)
                r = x @ wr.T
                if v.allowed is not None:
                    off = np.ones(ne, dtype=bool)
                    off[v.allowed[il]] = False
                    r[:, off] = -np.inf
                top = np.argpartition(-r, v.k - 1, axis=1)[:, :v.k]
                lg = np.take_along_axis(r, top, 1)
                pr = np.exp(lg - lg.max(axis=1, keepdims=True))
                pr = (pr / pr.sum(axis=1, keepdims=True)).astype(np.float32)
                if vi == 0:
                    sel = slice(None) if stat_mask is None else stat_mask
                    count[il] += np.bincount(top[sel].ravel(), minlength=ne)
                    mass[il] += np.bincount(top[sel].ravel(), weights=pr[sel].ravel(), minlength=ne)
                flat = top.ravel()
                order = np.argsort(flat, kind="stable")
                bounds = np.searchsorted(flat[order], np.arange(ne + 1))
                need[np.unique(flat)] = True
                plan.append((x, order // v.k, pr.ravel()[order], bounds, np.zeros((n, d), dtype=np.float32)))
            rg, ru, rd = (self.expert_reader(p + f"ffn_{s}_exps.weight") for s in ("gate", "up", "down"))
            for e in np.nonzero(need)[0]:
                wg, wu, wd = rg(e), ru(e), rd(e)
                for x, tok_idx, wts, bounds, y in plan:
                    a, b = bounds[e], bounds[e + 1]
                    if a == b:
                        continue
                    rows = tok_idx[a:b]
                    xs = x[rows]
                    g = xs @ wg.T
                    with np.errstate(over="ignore"):
                        act = g / (np.float32(1) + np.exp(-g)) * (xs @ wu.T)
                    y[rows] += wts[a:b, None] * (act @ wd.T)
            for v, pl in zip(variants, plan):
                v.h += pl[4]
            del plan, rg, ru, rd
            el = time.time() - t_start
            log(f"layer {il + 1}/{self.n_layer}, {el:.0f} s, about {el / (il + 1) * (self.n_layer - il - 1):.0f} s left")

        if not hidden_only:
            on = self.deq("output_norm.weight")
            for v in variants:
                v.h = rms(v.h, on, self.eps)
        return count, mass


def log_softmax(x):
    x = x - x.max(axis=1, keepdims=True)
    return x - np.log(np.exp(x).sum(axis=1, keepdims=True))


def score(net, variants, ids, loss_pos, tags, keep):
    """Compare every variant's predictions at loss_pos with the text and with variants[0]."""
    new_id = {old: new for new, old in enumerate(keep)}
    target = np.asarray([new_id[int(ids[i + 1])] for i in loss_pos])
    name = "token_embd.weight" if net.tied else "output.weight"
    log("unpacking the output matrix")
    wout = net.deq_rows(name, keep)
    names = sorted(set(tags))
    tags = np.asarray(tags)
    res = {v.name: {"nll": [], "hit": [], "same": [], "kl": []} for v in variants}
    for c in range(0, len(loss_pos), LOGIT_CHUNK):
        sel = loss_pos[c:c + LOGIT_CHUNK]
        tg = target[c:c + LOGIT_CHUNK]
        base_lp = base_top = None
        for v in variants:
            lp = log_softmax(v.h[sel] @ wout.T)
            top = lp.argmax(axis=1)
            if base_lp is None:
                base_lp, base_top = lp, top
            r = res[v.name]
            r["nll"].append(-lp[np.arange(len(sel)), tg])
            r["hit"].append(top == tg)
            r["same"].append(top == base_top)
            r["kl"].append((np.exp(base_lp) * (base_lp - lp)).sum(axis=1))
    out = {}
    for v in variants:
        r = {k: np.concatenate(x) for k, x in res[v.name].items()}
        row = {}
        for tag in ["all"] + names:
            m = np.ones(len(tags), dtype=bool) if tag == "all" else tags == tag
            row[tag] = {
                "positions": int(m.sum()),
                "perplexity": float(np.exp(r["nll"][m].mean())),
                "top1_text": float(r["hit"][m].mean()),
                "top1_same_as_base": float(r["same"][m].mean()),
                "kl_from_base": float(r["kl"][m].mean()),
            }
        out[v.name] = row
    return out


# ---- text

def load_samples(dirpath):
    """(source, question, answer) from the instruction data sets in dirpath. Printable ASCII only."""
    def ok(s):
        return all(c == "\n" or " " <= c <= "~" for c in s)

    out = []

    def add(src, q, a):
        q, a = q.strip(), a.strip()
        if ok(q) and ok(a) and 10 <= len(q) <= 600 and 40 <= len(a) <= 1200:
            out.append((src, q, a))

    p = os.path.join(dirpath, "databricks-dolly-15k.jsonl")
    if os.path.exists(p):
        for line in open(p, encoding="utf-8"):
            r = json.loads(line)
            add("dolly", r["instruction"] + ("\n\n" + r["context"] if r.get("context") else ""), r["response"])
    for fn, src in (("alpaca_data_cleaned.json", "alpaca"), ("code_alpaca_20k.json", "code")):
        p = os.path.join(dirpath, fn)
        if os.path.exists(p):
            for r in json.load(open(p, encoding="utf-8")):
                add(src, r["instruction"] + ("\n\n" + r["input"] if r.get("input") else ""), r["output"])
    return out


def build(net, samples, budget, system=SYSTEM):
    """Token sequences in the terminal's chat format, up to a token budget.
    Returns ids, ranges, loss positions (the next token is part of an answer), their
    source tags, and a mask of the positions behind the system prompt."""
    tok = net.tok
    ims, ime, nl = tok.id["<|im_start|>"], tok.id["<|im_end|>"], tok.encode("\n")
    head = [ims] + tok.encode("system\n" + system) + [ime] + nl + [ims] + tok.encode("user\n")
    mid = [ime] + nl + [ims] + tok.encode("assistant\n")
    if net.base_model:
        mid += [tok.id["<think>"]] + tok.encode("\n\n") + [tok.id["</think>"]] + tok.encode("\n\n")
    ids, ranges, loss, tags, behind = [], [], [], [], []
    used = {}
    for src, q, a in samples:
        seq = head + tok.encode(q) + mid
        first = len(seq)
        seq = (seq + tok.encode(a) + [ime])[:MAX_SEQ]
        if len(seq) - first < 8:
            continue
        if len(ids) + len(seq) > budget:
            break
        base = len(ids)
        ids += seq
        ranges.append((base, base + len(seq)))
        loss += range(base + first - 1, base + len(seq) - 1)
        tags += [src] * (len(seq) - first)
        behind += [False] * len(head) + [True] * (len(seq) - len(head))
        used[src] = used.get(src, 0) + 1
    log(f"{len(ranges)} sequences, {len(ids)} tokens, {len(loss)} answer positions, sources {used}")
    return ids, ranges, np.asarray(loss), tags, np.asarray(behind)


def pick(samples, seed, share=(("dolly", 0.4), ("alpaca", 0.4), ("code", 0.2))):
    """Shuffled mix of the sources; two different seeds give lists that may overlap,
    so split() below is used to keep statistics and evaluation text apart."""
    rnd = random.Random(seed)
    by = {}
    for s in samples:
        by.setdefault(s[0], []).append(s)
    for lst in by.values():
        rnd.shuffle(lst)
    out = []
    while all(by.get(src) for src, _ in share):
        src = rnd.choices([s for s, _ in share], [w for _, w in share])[0]
        out.append(by[src].pop())
    return out


def split(samples):
    """First half of the shuffled mix for statistics, second half for evaluation."""
    mix = pick(samples, 1)
    return mix[0::2], mix[1::2]


# ---- commands

def cmd_check(a):
    """The batch code against ref.py on one short chat, hidden state by hidden state."""
    net = Net(a.model, a.layers)
    m = ref.Model(a.model)
    m.max_layers = a.layers
    ids = ref.chat_prompt(m.tok, "What is the capital of France?", base_model=net.base_model)
    ids += m.tok.encode("The capital of France is Paris.")
    v = Variant("base", net.n_used, None)
    net.run(ids, [(0, len(ids))], [v], hidden_only=True)
    worst = 0.0
    for i, t in enumerate(ids):
        m.forward(t)
        hr = m.last_h
        err = float(np.abs(v.h[i] - hr).max() / np.abs(hr).max())
        worst = max(worst, err)
    print(f"{len(ids)} tokens, {net.n_layer} layers: largest relative difference {worst:.2e}")
    keep = net.keep_list()
    if a.keep_json:
        print("vocabulary rule equals the converter's list:", keep == json.load(open(a.keep_json))["keep"])
    sys.exit(0 if worst < 2e-3 else 1)


def cmd_stats(a):
    net = Net(a.model, a.layers)
    stat, _ = split(load_samples(a.text))
    ids, ranges, loss, tags, behind = build(net, stat, a.tokens)
    v = Variant("base", net.n_used, None)
    count, mass = net.run(ids, ranges, [v], stat_mask=behind, hidden_only=True)
    order = np.argsort(-mass, axis=1, kind="stable")
    json.dump({"model": os.path.basename(a.model), "tokens": int(behind.sum()), "used": net.n_used,
               "count": count.tolist(), "mass": mass.tolist(), "order": order.tolist()}, open(a.out, "w"))
    report(count, mass, net.n_used)


def report(count, mass, n_used):
    tot = count.sum(axis=1, keepdims=True)
    srt = -np.sort(-count, axis=1)
    ne = count.shape[1]
    print(f"experts never used: {(count == 0).sum()} of {count.size}")
    for n in (8, 16, 32, 48, 64, 96):
        if n < ne:
            cov = (srt[:, :n].sum(axis=1) / tot[:, 0])
            print(f"the {n:3d} most used experts of a layer take {cov.mean() * 100:5.1f}% of the calls "
                  f"(layers: {cov.min() * 100:.1f}% to {cov.max() * 100:.1f}%)")


def cmd_eval(a):
    net = Net(a.model, a.layers)
    order = None
    if a.stats:
        order = json.load(open(a.stats))["order"]
    variants = [Variant(nm, net.n_used, order) for nm in a.variants.split(",")]
    if variants[0].name != "base":
        sys.exit("the first variant must be base")
    _, ev = split(load_samples(a.text))
    ids, ranges, loss, tags, behind = build(net, ev, a.tokens)
    count, mass = net.run(ids, ranges, variants, stat_mask=behind)
    keep = json.load(open(a.keep_json))["keep"] if a.keep_json else net.keep_list()
    res = score(net, variants, ids, loss, tags, keep)
    cover = {}
    if order is not None:
        tot = count.sum()
        for n in (8, 16, 32, 48, 64, 96):
            got = sum(int(count[il][np.asarray(order[il][:n])].sum()) for il in range(net.n_layer))
            cover[n] = got / tot
    json.dump({"model": os.path.basename(a.model), "tokens": len(ids), "variants": res,
               "coverage_of_stats_order": cover, "count": count.tolist()}, open(a.out, "w"), indent=1)
    print(f"{'variant':12s} {'perplexity':>10s} {'top-1 text':>10s} {'same as base':>12s} {'KL from base':>12s}")
    for v in variants:
        r = res[v.name]["all"]
        print(f"{v.name:12s} {r['perplexity']:10.3f} {r['top1_text'] * 100:9.1f}% {r['top1_same_as_base'] * 100:11.1f}% {r['kl_from_base']:12.4f}")
    for n, c in cover.items():
        print(f"top {n} of the statistics order serve {c * 100:.1f}% of the calls in this text")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("cmd", choices=["check", "stats", "eval"])
    ap.add_argument("model")
    ap.add_argument("--text", help="directory with the instruction data sets")
    ap.add_argument("--tokens", type=int, default=8000)
    ap.add_argument("--layers", type=int, default=0)
    ap.add_argument("--stats")
    ap.add_argument("--variants", default="base")
    ap.add_argument("--keep-json", help="sidecar .json of a converted model: use its vocabulary list")
    ap.add_argument("--out", default="/dev/null")
    a = ap.parse_args()
    {"check": cmd_check, "stats": cmd_stats, "eval": cmd_eval}[a.cmd](a)


if __name__ == "__main__":
    main()
