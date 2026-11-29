#!/usr/bin/env python3
"""Run the engine test program in QEMU and compare it with the Python reference.

  run_engine.py MODEL.p5m [--text "..." | --ids 1,2,3] [--gen N] [--layers N]
                [--experts N] [--no-ref] [--ram MB]

The model file must have been made by tools/convert.py (the .json next to it
names the GGUF file it came from, which the reference reads).
"""
import argparse
import json
import os
import re
import struct
import subprocess
import sys
import time

import numpy as np

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, "tools"))
import ref  # noqa: E402

B = os.path.join(ROOT, "build")
T = os.path.join(ROOT, ".tools", "root")
QEMU = os.path.join(T, "usr/bin/qemu-system-aarch64")
MODEL_BASE, REQ_BASE = 0x50000000, 0x44000000
CPU, KERNEL = "cortex-a76", "engtest.img"
W_HID, W_XN, W_LOGITS = 0x0, 0x4000, 0x50000


def qemu_env():
    e = dict(os.environ)
    e["LD_LIBRARY_PATH"] = ":".join(d for d, _s, _f in os.walk(os.path.join(T, "usr/lib")))
    return e


def run(model, ids, gen, layers, experts, ram, timeout, kv_bytes=0):
    req = os.path.join(B, "eng-req.bin")
    with open(req, "wb") as f:
        f.write(struct.pack("<IIII", len(ids), gen, layers, experts))
        f.write(np.asarray(ids, dtype="<u4").tobytes())
    log = os.path.join(B, "eng-serial.log")
    if os.path.exists(log):
        os.remove(log)
    cmd = [QEMU, "-M", "virt,virtualization=on,highmem=off", "-cpu", CPU, "-smp", "4",
           "-m", str(ram), "-nic", "none", "-kernel", os.path.join(B, KERNEL),
           "-device", f"loader,file={model},addr={MODEL_BASE:#x},force-raw=on",
           "-device", f"loader,file={req},addr={REQ_BASE:#x},force-raw=on",
           "-serial", "file:" + log, "-display", "none", "-monitor", "stdio"]
    p = subprocess.Popen(cmd, stdin=subprocess.PIPE, stdout=subprocess.DEVNULL, stderr=subprocess.PIPE,
                         env=qemu_env(), cwd=ROOT)
    t0 = time.time()
    text = ""
    while time.time() - t0 < timeout:
        time.sleep(1)
        if p.poll() is not None:
            break
        if os.path.exists(log):
            text = open(log, errors="replace").read()
            if "engine done" in text or "exception" in text or "no model" in text:
                break
    dump = None
    mk = re.search(r"kv ([0-9a-f]+)", text)
    if kv_bytes and mk and p.poll() is None:
        kdump = os.path.join(B, "eng-kv.bin")
        if os.path.exists(kdump):
            os.remove(kdump)
        p.stdin.write(f"pmemsave {int(mk.group(1), 16):#x} {kv_bytes:#x} build/eng-kv.bin\n".encode())
        p.stdin.flush()
        for _ in range(240):
            time.sleep(0.25)
            if os.path.exists(kdump) and os.path.getsize(kdump) == kv_bytes:
                break
    m = re.search(r"work ([0-9a-f]+)", text)
    if m and p.poll() is None:
        work = int(m.group(1), 16)
        dump = os.path.join(B, "eng-work.bin")
        if os.path.exists(dump):
            os.remove(dump)
        p.stdin.write(f"pmemsave {work:#x} {0x200000:#x} build/eng-work.bin\n".encode())
        p.stdin.flush()
        for _ in range(40):
            time.sleep(0.25)
            if os.path.exists(dump) and os.path.getsize(dump) == 0x200000:
                break
    if p.poll() is None:
        p.stdin.write(b"quit\n")
        p.stdin.flush()
        try:
            p.wait(timeout=10)
        except subprocess.TimeoutExpired:
            p.kill()
    else:
        print("QEMU stopped:", p.stderr.read().decode()[:500])
    return text.replace("\r", ""), dump, time.time() - t0


def compare(name, a, b):
    a, b = a.astype(np.float64), b.astype(np.float64)
    err = np.abs(a - b).max()
    scale = np.abs(b).max() + 1e-30
    cos = float(a @ b / (np.linalg.norm(a) * np.linalg.norm(b) + 1e-30))
    print(f"  {name}: max difference {err:.3g} (largest value {scale:.3g}), cosine {cos:.8f}")
    if not np.isfinite(err):
        return 1.0                      # not-a-number anywhere is a failure
    return err / scale


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("model")
    ap.add_argument("--text")
    ap.add_argument("--ids")
    ap.add_argument("--gen", type=int, default=0)
    ap.add_argument("--layers", type=int, default=0)
    ap.add_argument("--experts", type=int, default=0)
    ap.add_argument("--no-ref", action="store_true")
    ap.add_argument("--kv", action="store_true", help="also compare the key/value cache of every layer")
    ap.add_argument("--ram", type=int, default=3072)
    ap.add_argument("--timeout", type=int, default=1800)
    ap.add_argument("--a72", action="store_true", help="Cortex-A72 and the build without dot-product instructions (Pi 4)")
    a = ap.parse_args()
    if a.a72:
        global CPU, KERNEL
        CPU, KERNEL = "cortex-a72", "engtest-a72.img"

    side = json.load(open(a.model + ".json"))
    keep = side["keep"]
    new_id = {old: new for new, old in enumerate(keep)}
    gguf_path = os.path.join(ROOT, "models", side["source"])
    m = ref.Model(gguf_path, exact=True)
    if side.get("expert_order") and side["n_expert"] < m.n_expert:
        m.allowed = side["expert_order"]        # a model with experts left out
    if m.n_expert and side.get("n_used", m.n_used) < m.n_used:
        m.experts_used = side["n_used"]
    if a.ids:
        ids = [int(x) for x in a.ids.split(",")]
    elif a.text is not None:
        ids = side["p_sys"] + [new_id[i] for i in m.tok.encode(a.text)] + side["p_asst"]
    else:
        ids = side["p_sys"][:1]
    print(f"{len(ids)} prompt tokens, generate {a.gen}, layers {a.layers or 'all'}")

    n_layers = a.layers or side.get("layers", m.n_layer)     # the file may hold fewer layers than the GGUF
    kv_bytes = 0
    if a.kv:
        lb = side["ctx"] * m.n_kv * (m.head_dim + 4)
        kv_bytes = n_layers * 2 * lb
    text, dump, secs = run(a.model, ids, a.gen, a.layers, a.experts, a.ram, a.timeout, kv_bytes)
    print(text.strip())
    print(f"emulator time {secs:.0f} s")
    got = [int(x) for x in re.findall(r"^tok (\d+)$", text, re.M)]
    if got:
        print("engine text:", repr(m.tok.decode([keep[i] for i in got])))
    if "engine done" not in text:
        sys.exit("engine did not finish")
    if a.no_ref or dump is None:
        return

    m.max_layers = n_layers
    if a.experts:
        m.experts_used = a.experts
    for t in ids:
        m.forward(keep[t])
    if a.kv:
        kvd = np.fromfile(os.path.join(B, "eng-kv.bin"), dtype=np.uint8)
        hb = m.head_dim + 4                     # a head in the cache: float scale, then bytes
        per = m.n_kv * hb
        lbf = side["ctx"] * per

        def unpack(raw):
            raw = raw.reshape(m.n_kv, hb)
            return raw[:, 4:].view(np.int8).astype(np.float32) * raw[:, :4].copy().view("<f4")

        for il in range(n_layers):
            for pos in range(len(ids)):
                ke = unpack(kvd[il * 2 * lbf + pos * per: il * 2 * lbf + (pos + 1) * per])
                ve = unpack(kvd[il * 2 * lbf + lbf + pos * per: il * 2 * lbf + lbf + (pos + 1) * per])
                kr, vr = m.kcache[il][pos], m.vcache[il][pos]
                dk = np.abs(ke - kr).max() / (np.abs(kr).max() + 1e-30)
                dv = np.abs(ve - vr).max() / (np.abs(vr).max() + 1e-30)
                flag = "  <--" if max(dk, dv) > 1e-4 else ""
                print(f"  layer {il} position {pos}: keys differ {dk:.2e}, values differ {dv:.2e}{flag}")
    work = np.fromfile(dump, dtype=np.uint8)
    n = m.n_embd
    worst = 0.0
    if a.gen == 0:
        hid = work[W_HID:W_HID + 4 * n].view("<f4")
        worst = max(worst, compare("hidden state", hid, m.last_h))
        logits = work[W_LOGITS:W_LOGITS + 4 * len(keep)].view("<f4")
        ref_logits = m.logits(rows=keep)
        worst = max(worst, compare("token scores", logits, ref_logits))
        same = int(np.argmax(logits)) == int(np.argmax(ref_logits))
        print(f"  best token: engine {int(np.argmax(logits))}, reference {int(np.argmax(ref_logits))}")
        if (n_layers != 1 or len(ids) > 8) and np.isfinite(logits).all():
            # Beyond one layer a single flipped 8-bit rounding is amplified (see test/ref_noise.py),
            # so the deep check is: same direction, same best token. With many positions a flip
            # can also happen in the 8-bit key/value cache of the first layer (a number exactly
            # between two steps), so long prompts get the same check with a tighter limit.
            x, y = logits.astype(np.float64), ref_logits.astype(np.float64)
            cos = x @ y / (np.linalg.norm(x) * np.linalg.norm(y))
            worst = 0.0 if (cos > (0.999 if n_layers == 1 else 0.99) and same) else 1.0
    else:
        want = []
        for _ in range(len(got)):
            nxt = int(np.argmax(m.logits(rows=keep)))
            want.append(nxt)
            if keep[nxt] in (m.tok.id["<|im_end|>"], m.tok.id["<|endoftext|>"]):
                break
            m.forward(keep[nxt])
        print("  engine tokens   :", got)
        print("  reference tokens:", want)
        print("  reference text:", repr(m.tok.decode([keep[i] for i in want])))
        worst = 0.0 if got == want else 1.0
    print("PASS" if worst < 2e-3 else "FAIL")
    sys.exit(0 if worst < 2e-3 else 1)


if __name__ == "__main__":
    main()
