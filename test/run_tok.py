#!/usr/bin/env python3
"""Compare the assembly tokenizer with the Python one on fixed and random strings.

  run_tok.py MODEL.p5m [number of random strings]
"""
import json
import os
import random
import struct
import subprocess
import sys
import time

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, "tools"))
import gguf  # noqa: E402
import ref   # noqa: E402

B = os.path.join(ROOT, "build")
T = os.path.join(ROOT, ".tools", "root")
QEMU = os.path.join(T, "usr/bin/qemu-system-aarch64")

FIXED = [
    "Hello, how are you?", "What is the capital of France?", "I'm fine, thanks. And you're?",
    "It's 42 degrees; isn't it?", "a", " ", "  ", "   leading spaces", "trailing spaces   ",
    "two  spaces  between", "line one\nline two", "blank line\n\nafter",
    "we'll they've I'd she's don't WON'T", "e-mail: someone@example.com", "3.14159 and 2,718",
    "(parentheses) [brackets] {braces}", "price: $19.99!!!", "x=y+z*2/(a-b)", "C:\\path\\file.txt",
    "https://example.com/a?b=c&d=e", "snake_case and camelCase and PascalCase", "ALL CAPS TEXT",
    "end with newline\n", "\nstart with newline", " \n ", "a  \n  b", "...", "?!", " ?", "' '",
    "'s 't 're 've 'm 'll 'd", "Don'T", "rock'n'roll", "1st 2nd 3rd 100th", "#hashtag @mention",
    "The quick brown fox jumps over the lazy dog.", "Supercalifragilisticexpialidocious",
    "antidisestablishmentarianism", "print('hello world')", "for i in range(10):\n    print(i)",
]


def main():
    model = sys.argv[1]
    n_rand = int(sys.argv[2]) if len(sys.argv) > 2 else 300
    side = json.load(open(model + ".json"))
    new_id = {old: new for new, old in enumerate(side["keep"])}
    tok = ref.Tokenizer(gguf.open_gguf(os.path.join(ROOT, "models", side["source"])))
    rnd = random.Random(1)
    alphabet = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJ0123456789" + "     " + ".,;:!?'\"()-_/\\@#$%&*+=<>[]{}|~^`" + "\n\n"
    strings = FIXED[:]
    for _ in range(n_rand):
        strings.append("".join(rnd.choice(alphabet) for _ in range(rnd.randint(1, 60))))
    for _ in range(n_rand // 3):                     # word-like strings
        words = ["".join(rnd.choice("abcdefghijklmnopqrstuvwxyz") for _ in range(rnd.randint(1, 9)))
                 for _ in range(rnd.randint(1, 10))]
        strings.append(rnd.choice([" ", "  ", ", ", ". ", "\n", "'s "]).join(words))
    req = os.path.join(B, "tok-req.bin")
    with open(req, "wb") as f:
        f.write(struct.pack("<I", len(strings)))
        for s in strings:
            b = s.encode()
            f.write(struct.pack("<I", len(b)) + b + bytes(-len(b) % 4))
    log = os.path.join(B, "tok-serial.log")
    if os.path.exists(log):
        os.remove(log)
    env = dict(os.environ)
    env["LD_LIBRARY_PATH"] = ":".join(d for d, _s, _f in os.walk(os.path.join(T, "usr/lib")))
    cmd = [QEMU, "-M", "virt,virtualization=on,highmem=off", "-cpu", "cortex-a76", "-m", "3072", "-nic", "none",
           "-kernel", os.path.join(B, "toktest.img"),
           "-device", f"loader,file={model},addr=0x50000000,force-raw=on",
           "-device", f"loader,file={req},addr=0x44000000,force-raw=on",
           "-serial", "file:" + log, "-display", "none"]
    p = subprocess.Popen(cmd, env=env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    t0 = time.time()
    text = ""
    while time.time() - t0 < 300:
        time.sleep(1)
        if os.path.exists(log):
            text = open(log, errors="replace").read()
            if "tokenizer done" in text or "exception" in text:
                break
    p.kill()
    lines = text.replace("\r", "").split("\n")
    bad = 0
    for i, s in enumerate(strings):
        want = [new_id[t] for t in tok.encode(s)]
        got = [int(x) for x in lines[i].split()] if i < len(lines) else None
        if got != want:
            bad += 1
            if bad <= 8:
                print(f"MISMATCH {s!r}\n  python  : {want}\n  assembly: {got}")
    print(f"{len(strings)} strings, {bad} mismatches")
    print("PASS" if bad == 0 and "tokenizer done" in text else "FAIL")
    sys.exit(0 if bad == 0 and "tokenizer done" in text else 1)


if __name__ == "__main__":
    main()
