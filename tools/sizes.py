#!/usr/bin/env python3
"""Size of each part of a built program, from its symbol table.

  sizes.py build/kilomind-pi5.elf
"""
import os
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
T = os.path.join(ROOT, ".tools", "root")
# (first symbol of the part, name of the part), in the order they appear in the image
PARTS = [
    ("_start", "boot, CPU setup, page table"), ("exc_sync", "fault report"), ("uart_init", "UART"),
    ("mbox_send", "firmware mailbox, delay"), ("con_init", "console"), ("putc", "text output"),
    ("smp_start", "cores"), ("eng_init", "engine: set-up, vector routines"), ("quant", "engine: input rounding"),
    ("dot_t2", "engine: weight kernels"), ("mm_job", "engine: matrix product"),
    ("kv_slot", "engine: attention"), ("silu_mul", "engine: feed-forward, experts"),
    ("embed", "engine: token in, scores out"), ("tok_class", "tokenizer"), ("getc", "chat"),
    ("x_event", "USB keyboard"),
    ("sd_wait", "SD card: commands, PIO, DMA"), ("sd_clock", "SD card: card start"), ("crc32", "SD card: checksum"),
    ("sd_ready", "model loader"), ("plat_init", "platform"), ("wrong_el", "main, messages"),
    ("font", "font"), ("_image_end", None),
]


def main():
    env = dict(os.environ)
    env["LD_LIBRARY_PATH"] = ":".join(d for d, _s, _f in os.walk(os.path.join(T, "usr/lib")))
    out = subprocess.run([os.path.join(T, "usr/bin/aarch64-linux-gnu-nm"), "-n", sys.argv[1]],
                         capture_output=True, text=True, env=env).stdout
    addr = {}
    for ln in out.splitlines():
        a, _t, name = ln.split()
        addr.setdefault(name, int(a, 16))
    present = [(addr[s], s, label) for s, label in PARTS if s in addr]
    present.sort()
    total = 0
    for (a, _s, label), (b, _s2, _l2) in zip(present, present[1:]):
        if label:
            print(f"{b - a:6d}  {label}")
            total += b - a
    print(f"{total:6d}  total (the image file is this minus zero padding at the end)")


if __name__ == "__main__":
    main()
