#!/usr/bin/env python3
"""Run the emulator builds in QEMU (raspi4b) and check what they print.

The emulator build is the same program with Raspberry Pi 4 addresses. It checks
the logic (boot, MMU, firmware mailbox, screen, SD card PIO, cores, fault
recovery, scrolling). It cannot check anything specific to the Pi 5.
"""
import os
import subprocess
import sys
import time

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
B = os.path.join(ROOT, "build")
T = os.path.join(ROOT, ".tools", "root")
QEMU = os.path.join(T, "usr/bin/qemu-system-aarch64")


def env():
    e = dict(os.environ)
    dirs = [d for d, _s, _f in os.walk(os.path.join(T, "usr/lib"))]
    e["LD_LIBRARY_PATH"] = ":".join(dirs)
    return e


def run(kernel, sd, seconds, shot=None, virt=False):
    log = os.path.join(B, "qemu-serial.log")
    if os.path.exists(log):
        os.remove(log)
    if virt:
        machine = ["-M", "virt,virtualization=on,highmem=off", "-cpu", "cortex-a72", "-m", "1024", "-nic", "none",
                   "-device", "sdhci-pci", "-device", "sd-card,drive=sd0",
                   "-drive", f"id=sd0,if=none,file={sd},format=raw"]
    else:
        machine = ["-M", "raspi4b", "-drive", f"file={sd},if=sd,format=raw"]
    cmd = [QEMU] + machine + ["-kernel", kernel, "-serial", "file:" + log,
                              "-display", "none", "-monitor", "stdio", "-no-reboot"]
    p = subprocess.Popen(cmd, stdin=subprocess.PIPE, stdout=subprocess.DEVNULL,
                         stderr=subprocess.DEVNULL, env=env())
    deadline = time.time() + seconds
    text = ""
    while time.time() < deadline:
        time.sleep(0.5)
        if os.path.exists(log):
            text = open(log, errors="replace").read()
            if "probe done" in text:
                break
    if shot:
        ppm = shot + ".ppm"
        p.stdin.write(f"screendump {ppm}\n".encode())
        p.stdin.flush()
        time.sleep(1.0)
    p.stdin.write(b"quit\n")
    p.stdin.flush()
    try:
        p.wait(timeout=5)
    except subprocess.TimeoutExpired:
        p.kill()
    if shot and os.path.exists(shot + ".ppm"):
        subprocess.run([sys.executable, os.path.join(ROOT, "tools/ppm2png.py"), shot + ".ppm", shot + ".png"],
                       check=True, stdout=subprocess.DEVNULL)
    return open(log, errors="replace").read().replace("\r", "\n")


def check(name, text, wanted, unwanted=()):
    ok = True
    for w in wanted:
        if w not in text:
            print(f"  FAIL {name}: missing {w!r}")
            ok = False
    for u in unwanted:
        if u in text:
            print(f"  FAIL {name}: found {u!r}")
            ok = False
    print(f"{'ok  ' if ok else 'FAIL'} {name}")
    return ok


def main():
    sd = os.path.join(B, "qemu-sd.img")
    subprocess.run([sys.executable, os.path.join(ROOT, "tools/mkimage.py"), "--out", sd,
                    "--kernel", os.path.join(B, "probe-qemu.img"), "--test-mib", "16", "--pad-mib", "4096"],
                   check=True, stdout=subprocess.DEVNULL)
    good = True

    t = run(os.path.join(B, "probe-qemu.img"), sd, 40, os.path.join(B, "screen-plain"))
    good &= check("plain build", t, [
        "kilomind probe 1 (emulator)  EL2",
        "RAM 2 GB",
        "screen 584x432 inside the margins  2 bytes/pixel",
        "text 73x27",
        "sd ok, mode 2: PIO",
        "cores 1-3 running: 1 1 1",
        "RAM check: 1 of 1 test words ok",
        "memory read MB/s",
        "probe done",
    ], ["exception", "FAULT WAS NOT TAKEN", "WRONG", "wrong data"])

    t = run(os.path.join(B, "probe-qemu-tests.img"), sd, 60, os.path.join(B, "screen-tests"))
    good &= check("test build (1920x1080, 32-bit colour, fault, scroll)", t, [
        "screen 1864x1032 inside the margins  4 bytes/pixel",
        "text 116x32",
        "test: reading an unmapped address",
        "!! exception: esr 96000005",
        "addr 0000007f00000000",
        "test: scroll line 69",
        "sd ok, mode 2: PIO",
        "cores 1-3 running: 1 1 1",
        "probe done",
    ], ["FAULT WAS NOT TAKEN", "WRONG", "wrong data"])

    t = run(os.path.join(B, "sdtest.img"), sd, 40, virt=True)
    good &= check("SD card with DMA (virt machine)", t, [
        "sd test on the virt machine",
        "sd ok, mode 2: PIO",
        "DMA",
        "checksum ok",
        "probe done",
    ], ["exception", "WRONG", "wrong data", "card start failed", "DMA read failed", "speed test failed"])
    sys.exit(0 if good else 1)


if __name__ == "__main__":
    main()
