#!/usr/bin/env python3
"""Run the terminal in QEMU (virt machine), type questions into it, save screenshots.

  run_kilomind.py MODEL.p5m [--ask "question" ...] [--shots NAME] [--ram MB] [--timeout S]
              [--kernel build/kilomind-virt.img] [--ramfile GIB]

Keyboard input goes in through the emulated serial port. With --ramfile the SD
image file is used as the emulated RAM (private mapping, the file is not
changed), so a big model inside it is in memory without being copied.
"""
import argparse
import os
import re
import socket
import subprocess
import sys
import time

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
B = os.path.join(ROOT, "build")
T = os.path.join(ROOT, ".tools", "root")
QEMU = os.path.join(T, "usr/bin/qemu-system-aarch64")


PLAIN = {" ": "spc", ",": "comma", ".": "dot", "/": "slash", "-": "minus", "=": "equal", ";": "semicolon",
         "'": "apostrophe", "[": "bracket_left", "]": "bracket_right", "\\": "backslash", "`": "grave_accent"}
SHIFT = {"?": "slash", "!": "1", "@": "2", "#": "3", "$": "4", "%": "5", "^": "6", "&": "7", "*": "8",
         "(": "9", ")": "0", "_": "minus", "+": "equal", ":": "semicolon", '"': "apostrophe", "<": "comma",
         ">": "dot", "{": "bracket_left", "}": "bracket_right", "|": "backslash", "~": "grave_accent"}


def qcode(ch):
    """QEMU key name for a character of the US keyboard layout."""
    if ch.islower() or ch.isdigit():
        return ch
    if ch.isupper():
        return "shift-" + ch.lower()
    if ch in PLAIN:
        return PLAIN[ch]
    return "shift-" + SHIFT[ch]


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("model")
    ap.add_argument("--ask", action="append", default=[])
    ap.add_argument("--shots", default="term")
    ap.add_argument("--ram", type=int, default=3072)
    ap.add_argument("--timeout", type=int, default=1800)
    ap.add_argument("--kernel", default=os.path.join(B, "kilomind-virt.img"))
    ap.add_argument("--smp", type=int, default=4)
    ap.add_argument("--usbkbd", action="store_true",
                    help="type on an emulated USB keyboard (xHCI) instead of the serial port")
    ap.add_argument("--usbhub", action="store_true", help="like --usbkbd, with the keyboard behind an emulated USB hub")
    ap.add_argument("--expect", action="append", default=[], help="text that must appear in the output")
    ap.add_argument("--midshot", type=float, default=0, help="also take a screenshot this many seconds after Enter")
    ap.add_argument("--bootshots", default="", help="seconds after start at which to take screenshots, e.g. 1.5,2.8,3.5")
    ap.add_argument("--pause", type=float, default=0, help="seconds to wait between the last character and Enter")
    ap.add_argument("--raspi4", action="store_true", help="run on QEMU's Raspberry Pi 4 model; the file is an SD card image")
    ap.add_argument("--sd", action="store_true",
                    help="the file is an SD card image: the terminal loads the model from the emulated card")
    ap.add_argument("--ramfile", type=int, default=0, metavar="GIB",
                    help="use the file itself as the emulated RAM of this size (for an SD image with a "
                         "big model: the model is then in memory without being copied)")
    a = ap.parse_args()

    env = dict(os.environ)
    env["LD_LIBRARY_PATH"] = ":".join(d for d, _s, _f in os.walk(os.path.join(T, "usr/lib")))
    sock = os.path.join(B, "term.sock")
    if os.path.exists(sock):
        os.remove(sock)
    cmd = [QEMU, "-cpu", "cortex-a76", "-smp", str(a.smp), "-nic", "none", "-kernel", a.kernel,
           "-device", "ramfb", "-display", "none", "-monitor", "stdio",
           "-serial", f"unix:{sock},server=on,wait=off"]
    if a.usbhub:                        # the keyboard behind a hub, as on the Raspberry Pi 4
        cmd += ["-device", "qemu-xhci,id=x", "-device", "usb-hub,bus=x.0,port=1", "-device", "usb-kbd,bus=x.0,port=1.2"]
        a.usbkbd = True
    elif a.usbkbd:
        cmd += ["-device", "qemu-xhci", "-device", "usb-kbd"]
    if a.ramfile:
        need = a.ramfile << 30
        if os.path.getsize(a.model) < need:
            os.truncate(a.model, need)          # sparse zeros at the end; cut again below
        cmd += ["-M", "virt,virtualization=on,highmem-ecam=off,memory-backend=ram0", "-m", f"{a.ramfile}G",
                "-object", f"memory-backend-file,id=ram0,mem-path={a.model},size={a.ramfile}G,share=off,reserve=off"]
    elif a.raspi4:
        # QEMU's Raspberry Pi 4: real Cortex-A72, firmware mailbox and screen; the model comes from the SD card
        cmd = [QEMU, "-M", "raspi4b", "-kernel", a.kernel, "-display", "none", "-monitor", "stdio",
               "-serial", f"unix:{sock},server=on,wait=off",
               "-drive", f"file={a.model},if=sd,format=raw,snapshot=on"]
    elif a.sd:
        cmd += ["-M", "virt,virtualization=on,highmem=off", "-m", str(a.ram),
                "-device", "sdhci-pci", "-device", "sd-card,drive=sd0",
                "-drive", f"id=sd0,if=none,file={a.model},format=raw,snapshot=on"]
    else:
        cmd += ["-M", "virt,virtualization=on,highmem=off", "-m", str(a.ram),
                "-device", f"loader,file={a.model},addr=0x50000000,force-raw=on"]
    p = subprocess.Popen(cmd, stdin=subprocess.PIPE, stdout=subprocess.DEVNULL, stderr=subprocess.PIPE,
                         env=env, cwd=ROOT)
    s = socket.socket(socket.AF_UNIX)
    for _ in range(100):
        try:
            s.connect(sock)
            break
        except OSError:
            time.sleep(0.1)
    s.settimeout(1.0)
    out = b""
    t0 = time.time()

    def pump(until, limit):
        nonlocal out
        start = len(out)
        t1 = time.time()
        while time.time() - t1 < limit:
            if p.poll() is not None:
                print("QEMU stopped:", p.stderr.read().decode()[:400])
                return False
            try:
                d = s.recv(4096)
                if d:
                    out += d
                    sys.stdout.write(d.decode(errors="replace").replace("\r", ""))
                    sys.stdout.flush()
            except socket.timeout:
                pass
            if re.search(until, out[start:].decode(errors="replace")):
                return True
        return False

    def shot(name):
        ppm = f"build/{name}.ppm"
        if os.path.exists(os.path.join(ROOT, ppm)):
            os.remove(os.path.join(ROOT, ppm))
        p.stdin.write(f"screendump {ppm}\n".encode())
        p.stdin.flush()
        for _ in range(40):
            time.sleep(0.25)
            if os.path.exists(os.path.join(ROOT, ppm)) and os.path.getsize(os.path.join(ROOT, ppm)) > 1000:
                break
        time.sleep(0.3)
        subprocess.run([sys.executable, os.path.join(ROOT, "tools/ppm2png.py"),
                        os.path.join(ROOT, ppm), os.path.join(ROOT, f"build/{name}.png")], stdout=subprocess.DEVNULL)

    last = 0.0
    for i, at in enumerate(float(x) for x in a.bootshots.split(",") if x):     # pictures during start-up
        pump(r"never matches\Z\A", at - last)
        last = at
        shot(f"{a.shots}-boot{i + 1}")
    ok = bool(re.search(r"> $", out.decode(errors="replace"))) or pump(r"> $", a.timeout)
    n = 0
    for q in a.ask:
        if not ok:
            break
        for ch in q.replace("\\b", "\b"):    # one key at a time, waiting for its echo; \b = Backspace
            mark = len(out)
            if a.usbkbd:
                p.stdin.write(f"sendkey {'backspace' if ch == chr(8) else qcode(ch)}\n".encode())
                p.stdin.flush()
            else:
                s.send(b"\x7f" if ch == "\b" else ch.encode())
            t1 = time.time()
            while time.time() - t1 < 60 and ch.encode() not in out[mark:]:
                try:
                    d = s.recv(4096)
                    if d:
                        out += d
                        sys.stdout.write(d.decode(errors="replace").replace("\r", ""))
                        sys.stdout.flush()
                except socket.timeout:
                    pass
        if a.pause:
            pump(r"never matches\Z\A", a.pause)
        if a.usbkbd:
            p.stdin.write(b"sendkey ret\n")
            p.stdin.flush()
        else:
            s.send(b"\r")
        if a.midshot:
            pump(r"never matches\Z\A", a.midshot)
            shot(f"{a.shots}-{n + 1}-mid")
        ok = pump(r"context \d+ of \d+\](\s+\[\d+ of \d+ experts loaded\])?\s+> $", a.timeout)
        n += 1
        shot(f"{a.shots}-{n}")
    if not a.ask:
        shot(f"{a.shots}-0")
    text = out.decode(errors="replace")
    for e in a.expect:
        if e not in text:
            print(f"\nMISSING in the output: {e!r}")
            ok = False
    print(f"\n--- {time.time() - t0:.0f} s in the emulator, {'ok' if ok else 'FAILED'}")
    try:
        p.stdin.write(b"quit\n")
        p.stdin.flush()
        p.wait(timeout=10)
    except Exception:
        p.kill()
    sys.exit(0 if ok else 1)


if __name__ == "__main__":
    main()
