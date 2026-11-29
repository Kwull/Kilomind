#!/usr/bin/env python3
"""Unpack llama.cpp (GGUF) quantized tensors into one common form.

Every K-quant type stores 256 weights per block. unpack() turns a block into

    weight[i] = d * scale[i // 16] * code[i]  -  dmin * minv[i // 16]

with small integers code, scale and minv, and one d and dmin per block. This is
exactly the arithmetic of llama.cpp's dequantize_row_* functions, so the values
are the file's values bit for bit. The model converter repacks this form for
the Pi; the reference implementation turns it into floats.
"""
import numpy as np

KVALUES_IQ4NL = np.array([-127, -104, -83, -65, -49, -35, -22, -10, 1, 13, 25, 38, 53, 69, 89, 113], dtype=np.int16)
BLOCK_BYTES = {"Q2_K": 84, "Q3_K": 110, "Q4_K": 144, "Q5_K": 176, "Q6_K": 210, "IQ4_XS": 136}


def _fp16(raw, off):
    return raw[:, off:off + 2].copy().view(np.float16).astype(np.float32)[:, 0]


def _scales_k4(q):
    """Q4_K / Q5_K: 8 six-bit scales and 8 six-bit mins packed in 12 bytes."""
    q = q.astype(np.int16)
    sc = np.empty((q.shape[0], 8), dtype=np.int16)
    mn = np.empty((q.shape[0], 8), dtype=np.int16)
    for j in range(4):
        sc[:, j] = q[:, j] & 63
        mn[:, j] = q[:, j + 4] & 63
    for j in range(4, 8):
        sc[:, j] = (q[:, j + 4] & 0xF) | ((q[:, j - 4] >> 6) << 4)
        mn[:, j] = (q[:, j + 4] >> 4) | ((q[:, j] >> 6) << 4)
    return np.repeat(sc, 2, axis=1), np.repeat(mn, 2, axis=1)


def unpack(type_name, data):
    """data: bytes of whole blocks. Returns (code, scale, minv, d, dmin):
    code int16 [nb, 256], scale and minv int16 [nb, 16], d and dmin float32 [nb]."""
    bb = BLOCK_BYTES[type_name]
    raw = np.frombuffer(data, dtype=np.uint8).reshape(-1, bb)
    nb = raw.shape[0]
    zeros16 = np.zeros((nb, 16), dtype=np.int16)
    zf = np.zeros(nb, dtype=np.float32)

    if type_name == "Q2_K":
        sc = raw[:, 0:16].astype(np.int16)
        qs = raw[:, 16:80].reshape(nb, 2, 1, 32).astype(np.int16)
        shifts = np.array([0, 2, 4, 6], dtype=np.int16).reshape(1, 1, 4, 1)
        code = ((qs >> shifts) & 3).reshape(nb, 256)
        return code, sc & 0xF, sc >> 4, _fp16(raw, 80), _fp16(raw, 82)

    if type_name == "Q3_K":
        hm = raw[:, 0:32].astype(np.int16)
        qs = raw[:, 32:96].reshape(nb, 2, 1, 32).astype(np.int16)
        aux = raw[:, 96:108].copy().view("<u4").astype(np.uint32)
        a0, a1, tmp = aux[:, 0], aux[:, 1], aux[:, 2]
        k1, k2 = np.uint32(0x03030303), np.uint32(0x0F0F0F0F)
        out = np.empty((nb, 4), dtype="<u4")
        out[:, 2] = ((a0 >> 4) & k2) | (((tmp >> 4) & k1) << 4)
        out[:, 3] = ((a1 >> 4) & k2) | (((tmp >> 6) & k1) << 4)
        out[:, 0] = (a0 & k2) | (((tmp >> 0) & k1) << 4)
        out[:, 1] = (a1 & k2) | (((tmp >> 2) & k1) << 4)
        scale = out.view(np.uint8).reshape(nb, 16).astype(np.int16) - 32
        shifts = np.array([0, 2, 4, 6], dtype=np.int16).reshape(1, 1, 4, 1)
        low = (qs >> shifts) & 3                                    # [nb, half, j, l]
        bit = np.arange(8, dtype=np.int16).reshape(1, 2, 4, 1)      # mask bit = 4 * half + j
        high = (hm.reshape(nb, 1, 1, 32) >> bit) & 1
        code = (low + 4 * high).reshape(nb, 256)
        d = _fp16(raw, 108)
        # value = d * scale * (code - 4)  ==  d * scale * code - d * (4 * scale)
        return code, scale, 4 * scale, d, d.copy()

    if type_name in ("Q4_K", "Q5_K"):
        d, dmin = _fp16(raw, 0), _fp16(raw, 2)
        scale, minv = _scales_k4(raw[:, 4:16])
        if type_name == "Q4_K":
            qs = raw[:, 16:144].reshape(nb, 4, 32).astype(np.int16)
            code = np.stack([qs & 0xF, qs >> 4], axis=2).reshape(nb, 256)
        else:
            qh = raw[:, 16:48].astype(np.int16).reshape(nb, 1, 32)
            qs = raw[:, 48:176].reshape(nb, 4, 32).astype(np.int16)
            pair = np.arange(4, dtype=np.int16).reshape(1, 4, 1)
            lo = (qs & 0xF) + 16 * ((qh >> (2 * pair)) & 1)
            hi = (qs >> 4) + 16 * ((qh >> (2 * pair + 1)) & 1)
            code = np.stack([lo, hi], axis=2).reshape(nb, 256)
        return code, scale, minv, d, dmin

    if type_name == "Q6_K":
        ql = raw[:, 0:128].reshape(nb, 2, 2, 32).astype(np.int16)     # [half][0: l, 1: l + 32]
        qh = raw[:, 128:192].reshape(nb, 2, 32).astype(np.int16)
        scale = raw[:, 192:208].copy().view(np.int8).astype(np.int16)
        q1 = (ql[:, :, 0] & 0xF) | (((qh >> 0) & 3) << 4)
        q2 = (ql[:, :, 1] & 0xF) | (((qh >> 2) & 3) << 4)
        q3 = (ql[:, :, 0] >> 4) | (((qh >> 4) & 3) << 4)
        q4 = (ql[:, :, 1] >> 4) | (((qh >> 6) & 3) << 4)
        code = np.stack([q1, q2, q3, q4], axis=2).reshape(nb, 256) - 32
        return code, scale, zeros16, _fp16(raw, 208), zf

    if type_name == "IQ4_XS":
        d = _fp16(raw, 0)
        sh = raw[:, 2:4].copy().view("<u2").astype(np.int32)[:, 0]
        sl = raw[:, 4:8].astype(np.int32)
        ls = np.empty((nb, 8), dtype=np.int32)
        for ib in range(8):
            ls[:, ib] = ((sl[:, ib // 2] >> (4 * (ib % 2))) & 0xF) | (((sh >> (2 * ib)) & 3) << 4)
        scale = np.repeat((ls - 32).astype(np.int16), 2, axis=1)
        qs = raw[:, 8:136].reshape(nb, 8, 16)
        code = np.stack([KVALUES_IQ4NL[qs & 0xF], KVALUES_IQ4NL[qs >> 4]], axis=2).reshape(nb, 256)
        return code, scale, zeros16, d, zf

    raise ValueError(f"unsupported type {type_name}")


def to_float(code, scale, minv, d, dmin):
    """Float32 weights [nb, 256] from the common form, in llama.cpp's order of operations."""
    dl = (d[:, None] * scale.astype(np.float32)).astype(np.float32)      # [nb, 16]
    ml = (dmin[:, None] * minv.astype(np.float32)).astype(np.float32)
    w = np.repeat(dl, 16, axis=1) * code.astype(np.float32) - np.repeat(ml, 16, axis=1)
    return w.astype(np.float32)


def dequantize(type_name, data, count):
    """Float32 weights of a tensor of any supported type."""
    if type_name == "F32":
        return np.frombuffer(data, dtype="<f4", count=count).copy()
    if type_name == "F16":
        return np.frombuffer(data, dtype="<f2", count=count).astype(np.float32)
    if type_name == "BF16":
        u = np.frombuffer(data, dtype="<u2", count=count).astype(np.uint32) << 16
        return u.view(np.float32).copy()
    if type_name == "Q8_0":
        raw = np.frombuffer(data, dtype=np.uint8).reshape(-1, 34)
        d = raw[:, 0:2].copy().view(np.float16).astype(np.float32)
        q = raw[:, 2:34].copy().view(np.int8).astype(np.float32)
        return (d * q).reshape(-1)[:count].astype(np.float32)
    return to_float(*unpack(type_name, data)).reshape(-1)[:count]
