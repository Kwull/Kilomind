# Release files

The program and the files a Raspberry Pi needs on the boot partition to start it. The model is not here: it is 6.6 GiB (Pi 4) or 9.5 GiB (Pi 5) and is built with the tools, see `docs/models.md`.

`make release` copies the current build into this folder and rewrites `SHA256SUMS`.

## pi4: Raspberry Pi 4 Model B, 8 GB

This is the release. It runs on the owner's board.

| File | Bytes | What it is |
|---|---|---|
| `kernel_pk.img` | 9,972 | 10KILOMIND, packed with its own unpacker. `config.txt` starts this one |
| `kernel8.img` | 20,960 | The same program, not packed |
| `config.txt` | | Which file to start, the 1600 x 720 mode of the Waveshare 10.4HP-CAPQLED panel, CPU at 1.8 GHz |
| `start4.elf`, `fixup4.dat` | | The Pi's own firmware (Broadcom, see `LICENCE.broadcom`). The Pi 4 cannot start any program without it |
| `bcm2711-rpi-4-b.dtb` | | Device tree. The program never reads it, but the firmware does not start the program without it |

## pi5: Raspberry Pi 5

Built from the same sources. It has only run in the emulator, never on a real Pi 5.

| File | Bytes | What it is |
|---|---|---|
| `kernel_2712.img` | 21,572 | 10KILOMIND, not packed. `config.txt` starts this one |
| `kernel_pk.img` | 10,607 | The same program, packed |
| `config.txt` | | Settings for the firmware |
| `bcm2712-rpi-5-b.dtb`, `bcm2712d0-rpi-5-b.dtb`, `overlays/bcm2712d0.dtbo` | | Device trees (from the Linux kernel, see `COPYING.linux`) |

The Pi 5 keeps its firmware in its EEPROM, so there is no `start4.elf` here.

## Making a card

1. A FAT32 partition at the start of the card with the files of one folder.
2. The model file written to the card from block 0x90000 (byte 0x12000000) on, outside any file system. The program reads it by block number.

`tools/mkimage.py` builds such an image from a converted model; `docs/run-on-pi4.md` and `docs/run-on-pi.md` have the steps.
