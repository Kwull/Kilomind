#!/usr/bin/env python3
"""Search the order of the program's units for the smallest packed file.

The packer predicts every byte from what came before, so which routine follows which
changes the result. This tries random moves of single units and keeps a move when the
packed size (estimated by the real packer with a fixed set of models) gets smaller.
Crinkler does the same for 4k intros.

  order.py OBJECT UNITS.txt MODELS.pk ORDER.txt [tries] [seed]

OBJECT: the assembled program (one .o with a section per unit, from tools/units.py).
MODELS.pk: a packed file from an earlier run; its model sets are used for the estimates.
ORDER.txt: read as the starting order if it exists, rewritten whenever a better one is found.
"""
import os
import random
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
T = os.path.join(ROOT, ".tools/root/usr/bin/aarch64-linux-gnu-")
ENV = dict(os.environ)
ENV["LD_LIBRARY_PATH"] = ":".join(d for d, _s, _f in os.walk(os.path.join(ROOT, ".tools/root/usr/lib")))


def sh(*a, **k):
    return subprocess.run(a, check=True, capture_output=True, text=True, env=ENV, **k).stdout


def main():
    obj, units_file, models, order_file = sys.argv[1:5]
    tries = int(sys.argv[5]) if len(sys.argv) > 5 else 2000
    rnd = random.Random(int(sys.argv[6]) if len(sys.argv) > 6 else 1)
    work = os.path.join(os.path.dirname(obj), "order-work")
    os.makedirs(work, exist_ok=True)
    units = [l.split() for l in open(units_file)]
    kind = {n: k for n, k, _f in units}
    order = [n for n, _k, _f in units]
    if os.path.exists(order_file):
        named = [x.strip() for x in open(order_file) if x.strip() in kind]
        order = named + [n for n in order if n not in named]

    def cost(order):
        open(f"{work}/o.txt", "w").write("\n".join(order) + "\n")
        sh(sys.executable, f"{ROOT}/tools/units.py", "ld", f"{work}/o.txt", f"{work}/o.ld")
        sh(T + "ld", "-T", f"{work}/o.ld", "-e", "_start", "-o", f"{work}/o.elf", obj)
        sh(T + "objcopy", "-O", "binary", f"{work}/o.elf", f"{work}/o.bin")
        sh(sys.executable, f"{ROOT}/tools/trim.py", f"{work}/o.bin", f"{work}/o.img")
        sym = {l.split()[2]: int(l.split()[0], 16) for l in sh(T + "nm", f"{work}/o.elf").splitlines() if len(l.split()) == 3}
        ce, de = sym["_code_end"] - sym["_start"], sym["_data_end"] - sym["_start"]
        sh(sys.executable, f"{ROOT}/tools/pack.py", "--filter", f"{work}/o.img", f"{work}/o.f", f"{work}/o.inc", str(ce))
        return float(sh(f"{ROOT}/build/cmpack", f"{work}/o.f", f"{work}/o.pk", str(os.path.getsize(f"{work}/o.f")), str(os.path.getsize(f"{work}/o.f")), "masks-from", models))

    best = cost(order)
    print(f"start {best:.0f}", flush=True)
    for t in range(tries):
        new = order[:]
        i = rnd.randrange(len(new))
        u = new.pop(i)
        if rnd.random() < 0.5:                  # next to a unit of the same source file or anywhere
            j = rnd.randrange(len(new) + 1)
        else:
            j = max(0, min(len(new), i + rnd.randint(-4, 4)))
        new.insert(j, u)
        c = cost(new)
        if c < best:
            best, order = c, new
            open(order_file, "w").write("\n".join(order) + "\n")
            print(f"try {t}: {best:.0f}  ({u} moved)", flush=True)
    print(f"end {best:.0f}", flush=True)


if __name__ == "__main__":
    main()
