#!/usr/bin/env python3
"""How far apart are two correct implementations?

Runs the Python reference twice on the same tokens: once summing the matrix
products in 32 bits, once in 64 bits. Both are correct; they differ only by
rounding noise. Because every matrix input is rounded to 8 bits, such noise
can flip a rounding now and then, and the flip is then amplified by the
following layers. The size of the difference seen here is the size of
difference that must be accepted between the Pi engine and the reference.

  ref_noise.py MODEL.gguf id,id,id [layers]
"""
import os
import sys

import numpy as np

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "tools"))
import ref  # noqa: E402


class Ref32(ref.Model):
    def mm(self, wmat, x):
        return (wmat @ ref.fake_quant(x)).astype(np.float32)


def main():
    path, ids = sys.argv[1], [int(x) for x in sys.argv[2].split(",")]
    layers = int(sys.argv[3]) if len(sys.argv) > 3 else 0
    a, b = ref.Model(path, exact=True), Ref32(path, exact=True)
    a.max_layers = b.max_layers = layers
    for t in ids:
        a.forward(t)
        b.forward(t)
    x, y = a.last_h.astype(np.float64), b.last_h.astype(np.float64)
    cos = x @ y / (np.linalg.norm(x) * np.linalg.norm(y))
    print(f"{len(ids)} tokens, {layers or a.n_layer} layers: max difference {np.abs(x - y).max():.3g} "
          f"(largest value {np.abs(x).max():.3g}), cosine {cos:.8f}")
    for il in range(layers or a.n_layer):
        for pos in range(len(ids)):
            dk = np.abs(a.kcache[il][pos] - b.kcache[il][pos]).max() / np.abs(a.kcache[il][pos]).max()
            if dk > 1e-4:
                print(f"  first difference above 1e-4: layer {il}, position {pos} ({dk:.2e})")
                return


if __name__ == "__main__":
    main()
