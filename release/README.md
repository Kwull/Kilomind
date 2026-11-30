# Release files

The program and the files a Raspberry Pi needs on the boot partition to start it. The model is not here: it is 6.6 GiB (Pi 4) or 9.5 GiB (Pi 5) and is built with the tools, see `docs/models.md`.

`make release` copies the current build into this folder and rewrites `SHA256SUMS`.

## pi4: Raspberry Pi 4 Model B, 8 GB

This is the release. It runs on the owner's board.

| File | Bytes | What it is |
|---|---|---|
| `kernel_pk.img` | 9,972 | 10KILOMIND, packed with its own unpacker (20,960 bytes once unpacked in memory) |
| `config.txt` | | The program's file name, the 1600 x 720 mode of the Waveshare 10.4HP-CAPQLED panel, CPU at 1.8 GHz |
| `start4.elf`, `fixup4.dat` | | The Pi's own firmware (Broadcom, see `LICENCE.broadcom`). The Pi 4 cannot start any program without it |
| `bcm2711-rpi-4-b.dtb` | | Device tree. The program never reads it, but the firmware does not start the program without it |

## pi4-demo: the release without a keyboard

For photos and video on the owner's machine: the program types a script of questions by itself. Two files to copy onto a card that already has the release: `kernel_demo.img` (10,314 bytes) and a `config.txt` that names it. `docs/demo.md` has the script with its times.

## pi4-selftalk: the model talks with itself

Demo 2. No keyboard and no script: the model writes its own questions, drawn at random, and answers them. One dialog per subject until the context is nearly full, then a new one. No USB code. `kernel_selftalk.img` (7,652 bytes) and a `config.txt` that names it.

## pi4-min: the smallest build

Demo 3. The same self-talk and the same screen, with the whole model read before the chat starts and everything else removed that a machine without a keyboard does not need. `kernel_min.img` (7,328 bytes) and a `config.txt` that names it.

## pi5: Raspberry Pi 5

Built from the same sources. It has only run in the emulator, never on a real Pi 5.

| File | Bytes | What it is |
|---|---|---|
| `kernel_pk.img` | 10,607 | 10KILOMIND, packed with its own unpacker (21,572 bytes once unpacked in memory) |
| `config.txt` | | Settings for the firmware |
| `bcm2712-rpi-5-b.dtb`, `bcm2712d0-rpi-5-b.dtb`, `overlays/bcm2712d0.dtbo` | | Device trees (from the Linux kernel, see `COPYING.linux`) |

The Pi 5 keeps its firmware in its EEPROM, so there is no `start4.elf` here.

## Making a card

1. A FAT32 partition at the start of the card with the files of one folder.
2. The model file written to the card from block 0x90000 (byte 0x12000000) on, outside any file system. The program reads it by block number.

`tools/mkimage.py` builds such an image from a converted model; `docs/run-on-pi4.md` and `docs/run-on-pi.md` have the steps.
