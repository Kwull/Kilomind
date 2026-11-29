#!/usr/bin/env python3
"""Build the SD card image: one file that boots the Pi 5 and carries the data.

Layout (512-byte blocks):
  block 0            partition table (MBR)
  block 8192         partition 1, FAT32, 256 MiB: config.txt, the program, device tree files
  block 0x90000      partition 2, raw data. For now a read-test area:
                     1 header block, then pattern blocks from block 0x90008.
                     Later the model file goes here.

Usage:
  mkimage.py --out build/kilomind-pi5-probe-card.img --kernel build/probe.img \
             [--kernel-gz build/probe-gz.img] [--test-mib 8] [--pad-mib 4096]
  mkimage.py --update build/kilomind-pi5-card.img --kernel-packed build/kilomind-pi5-packed.img

--update is for a file that already holds a model at block 0x90000 (written
there by tools/convert.py --offset 0x12000000): only the partition table and
the boot partition are written, the model stays as it is.
"""
import argparse
import os
import shutil
import struct
import subprocess
import sys
import tempfile
import zlib

BLOCK = 512
FAT_LBA = 8192
FAT_MIB = 256
DATA_LBA = 0x90000          # must match TEST_LBA in src/defs.inc
PATTERN_OFFSET = 8          # pattern starts this many blocks after the header
HDR_MAGIC = 0x544C3550      # "P5LT"
BLK_MAGIC = 0x4D4C3550      # "P5LM"
MODEL_MAGIC = 0x334C3550    # "P5L3", the model file (tools/convert.py)

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
TOOLS = os.path.join(ROOT, ".tools", "root")


def tool_env():
    env = dict(os.environ)
    libdirs = []
    for base in ("usr/lib", "lib"):
        top = os.path.join(TOOLS, base)
        for d, _dirs, _files in os.walk(top):
            libdirs.append(d)
    env["LD_LIBRARY_PATH"] = ":".join(libdirs)
    env["MTOOLS_SKIP_CHECK"] = "1"
    return env


def find(name, extra=()):
    for d in list(extra) + [os.path.join(TOOLS, "usr/bin"), os.path.join(TOOLS, "usr/sbin"),
                             "/usr/sbin", "/sbin", "/usr/bin"]:
        p = os.path.join(d, name)
        if os.path.exists(p):
            return p
    sys.exit(f"tool not found: {name} (run tools/get-tools.sh)")


def make_fat(files, label="KILOMIND"):
    """Return the bytes of a FAT32 volume holding files = [(path on card, local path)]."""
    env = tool_env()
    with tempfile.TemporaryDirectory() as tmp:
        img = os.path.join(tmp, "fat.img")
        with open(img, "wb") as f:
            f.truncate(FAT_MIB * 1024 * 1024)
        subprocess.run([find("mkfs.vfat"), "-F", "32", "-n", label, "-i", "50354C4D", img],
                       check=True, stdout=subprocess.DEVNULL)
        made = set()
        for card_path, local in files:
            parts = card_path.split("/")
            for i in range(1, len(parts)):
                d = "/".join(parts[:i])
                if d not in made:
                    subprocess.run([find("mmd"), "-i", img, "::" + d], check=True, env=env)
                    made.add(d)
            subprocess.run([find("mcopy"), "-i", img, local, "::" + card_path], check=True, env=env)
        return open(img, "rb").read()


def pattern_block(lba):
    return struct.pack("<II", BLK_MAGIC, lba) + bytes([lba & 0xFF]) * (BLOCK - 8)


def mbr(total_blocks):
    def entry(ptype, start, count):
        return struct.pack("<B3sB3sII", 0, b"\xfe\xff\xff", ptype, b"\xfe\xff\xff", start, count)
    table = entry(0x0C, FAT_LBA, FAT_MIB * 2048)                    # FAT32, LBA
    table += entry(0xDA, DATA_LBA, total_blocks - DATA_LBA)         # raw data
    table += bytes(32)
    return bytes(440) + struct.pack("<I", 0x50354C4D) + bytes(2) + table + b"\x55\xaa"


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--out")
    ap.add_argument("--update")
    ap.add_argument("--kernel", help="a program that is not packed (the probe); stored under the board's default name")
    ap.add_argument("--kernel-gz")
    ap.add_argument("--board", default="pi5", choices=["pi5", "pi4"])
    ap.add_argument("--extra", action="append", default=[], metavar="NAME=FILE", help="one more file for the boot partition")
    ap.add_argument("--kernel-packed", help="the program with its own unpacker (tools/pack.py), stored as kernel_pk.img")
    ap.add_argument("--test-mib", type=int, default=8)
    ap.add_argument("--pad-mib", type=int, default=0,
                    help="grow the file to this size (QEMU's SD card model wants a power of two, "
                         "and 4096 or more to behave like a real SDHC card)")
    a = ap.parse_args()

    fw = os.path.join(ROOT, "boot", "firmware")
    if a.board == "pi4":
        # The Pi 4 needs its second-stage firmware on the card (the Pi 5 has it in the EEPROM).
        files = [
            ("config.txt", os.path.join(ROOT, "boot", "config-pi4.txt")),
            ("start4.elf", os.path.join(fw, "start4.elf")),
            ("fixup4.dat", os.path.join(fw, "fixup4.dat")),
            # The firmware does not start the program without the device tree file (tried on the
            # owner's board: it stays at its coloured test picture), although the program never reads it.
            ("bcm2711-rpi-4-b.dtb", os.path.join(fw, "bcm2711-rpi-4-b.dtb")),
        ]
        # Left out on the owner's wish (2026-11-28): the Bluetooth overlay (only the debug UART
        # used it) and the licence texts (boot/firmware has them; put LICENCE.broadcom back on a
        # card that is passed on to someone else).
    else:
        files = [
            ("config.txt", os.path.join(ROOT, "boot", "config.txt")),
            ("bcm2712-rpi-5-b.dtb", os.path.join(fw, "bcm2712-rpi-5-b.dtb")),
            ("bcm2712d0-rpi-5-b.dtb", os.path.join(fw, "bcm2712d0-rpi-5-b.dtb")),
            ("overlays/bcm2712d0.dtbo", os.path.join(fw, "overlays", "bcm2712d0.dtbo")),
            ("COPYING.linux", os.path.join(fw, "COPYING.linux")),
        ]
    plain = "kernel8.img" if a.board == "pi4" else "kernel_2712.img"
    if a.kernel_packed:
        # The terminal: the packed program is the only program file (config.txt names kernel_pk.img).
        files.insert(1, ("kernel_pk.img", a.kernel_packed))
    elif a.kernel:
        # The probe is not packed: store it under the board's default name and name that in config.txt.
        files.insert(1, (plain, a.kernel))
        text = open(files[0][1]).read().replace("\nkernel=kernel_pk.img\n", "\nkernel=" + plain + "\n")
        tmp = os.path.join(ROOT, "build", "config-" + a.board + "-plain.txt")
        open(tmp, "w").write(text)
        files[0] = ("config.txt", tmp)
    else:
        sys.exit("give --kernel-packed (terminal) or --kernel (probe)")
    if a.kernel_gz:
        files.append(("kernel_gz.img", a.kernel_gz))
    for item in a.extra:
        name, path = item.split("=", 1)
        files.append((name, path))
    fat = make_fat(files)

    if a.update:
        with open(a.update, "r+b") as f:
            f.seek(DATA_LBA * BLOCK)
            magic, _ver, model_size = struct.unpack("<IIQ", f.read(16))
            if magic != MODEL_MAGIC:
                sys.exit("no model at block 0x90000 of " + a.update)
            total_blocks = DATA_LBA + (model_size + BLOCK - 1) // BLOCK
            f.seek(0)
            f.write(mbr(total_blocks))
            f.seek(FAT_LBA * BLOCK)
            f.write(fat)
            f.seek(0, 2)
            size = max(f.tell(), a.pad_mib * 1024 * 1024)
            f.truncate(size)
        print(f"{a.update}: {size // (1024 * 1024)} MiB, model of {model_size // (1024 * 1024)} MiB kept")
        return

    nblocks = a.test_mib * 2048
    pattern = b"".join(pattern_block(DATA_LBA + PATTERN_OFFSET + i) for i in range(nblocks))
    crc = zlib.crc32(pattern) & 0xFFFFFFFF
    header = struct.pack("<III", HDR_MAGIC, nblocks, crc).ljust(BLOCK, b"\0")

    total_blocks = DATA_LBA + PATTERN_OFFSET + nblocks
    with open(a.out, "wb") as f:
        f.write(mbr(total_blocks))
        f.seek(FAT_LBA * BLOCK)
        f.write(fat)
        f.seek(DATA_LBA * BLOCK)
        f.write(header)
        f.seek((DATA_LBA + PATTERN_OFFSET) * BLOCK)
        f.write(pattern)
        size = total_blocks * BLOCK
        size = max(size, a.pad_mib * 1024 * 1024)
        f.truncate(size)
    print(f"{a.out}: {size // (1024 * 1024)} MiB, test area {nblocks} blocks, crc32 {crc:08x}")


if __name__ == "__main__":
    main()
