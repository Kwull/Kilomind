# 10KILOMIND on the Raspberry Pi 4 (8 GB): the release

`build/kilomind-pi4.img` (6.8 GiB) is the SD card image for the owner's Raspberry Pi 4 Model B with 8 GB: the program and Qwen3-30B-A3B-Instruct-2507 with the 80 most used of its 128 experts per layer, context 2,048 tokens. This is the version that runs on the board.

The release is built for that one machine: the Waveshare 10.4HP-CAPQLED panel (1600 x 720) in its case, a keyboard on a USB 2 port, a card that does 1.8 V and DDR50. It has no fallbacks for other hardware.

## Files on the card

The first partition (FAT32) needs five files:

| File | What it is |
|---|---|
| `start4.elf` | The Pi 4's firmware |
| `fixup4.dat` | Belongs to it |
| `bcm2711-rpi-4-b.dtb` | Device tree. The program never reads it, but without it the firmware does not start the program |
| `config.txt` | Names the program file, sets the panel's display mode, `force_turbo=1` and `arm_boost=1` |
| the program | `kernel_pk.img`, 9,972 bytes: the program packed, with its own unpacker |

The image holds the program a second time as `kernel8.img` (20,960 bytes, the same program plain). `config.txt` names the packed file. For the plain one put a `#` in front of `kernel=kernel_pk.img` and remove the `#` in front of `kernel=kernel8.img`. The number at the bottom left of the screen says which file ran. The file that is not named can be deleted.

The model is not a file: it sits behind the partition, from block 0x90000 of the card.

`build/pi4-card/` has all six files of the boot partition (the five above and `kernel8.img`), for copying onto a card that was flashed before.

## Steps

1. Flash `kilomind-pi4.img` with Raspberry Pi Imager ("Use custom", no OS customisation) to a card of 8 GB or more.
2. Keyboard into one of the black USB 2 ports. It must be there at power-on.
3. Card into the Pi 4, power on.

## What the screen shows

1. The logo 10KILOMIND at the top left. At the bottom left the size of the program file (`9972 bytes`) and `Raspberry Pi 4, 8 GB RAM`.
2. Right of the logo the model's name and `48 layers, 80 experts (8/token), vocab 92579, ctx 2048`. They stay there.
3. The expert map at the right fills with colour, column by column, while the shared 573 MiB of the model load. The percentage stands in big letters at the top right.
4. `loaded in 13.0 s, 43 MB/s` (the measured values on the owner's board).
5. The map in its resting state and the prompt `> `. The map has a column per layer and a row per expert: dark cells are experts still on the card, lighter ones are in RAM. The background loading fills it row by row while the program waits. Under the map: `pink RAM orange read dark SD`.
6. During an answer the cells of the experts in use light up: pink if the expert was in RAM, orange if it was just read from the card. A grey bar above the map marks the layer in work. Tokens per second stand in big letters at the top right.
7. After each answer: `[n tokens, x.x t/s, context a of b]`.

Everything is drawn inside margins that fit the owner's case: 28 pixels at the left, 64 at the right, 24 at the top and bottom.

Measured on the owner's board: 13.0 s for the shared part at 43 MB/s, CPU at 1,800 MHz, 2.7 tokens per second once all experts are in memory. While experts still come from the card, answers are much slower (0.3 tokens per second in the first run). The board's EEPROM tries USB before the card, which adds about 25 seconds before the program starts.

## Keys

| Key | Effect |
|---|---|
| Printable characters | Typed into the line. The finished words of the line run through the model while you type, so the answer starts soon after Enter |
| Backspace | Erases the last character |
| Enter | Sends the question |
| Esc, at the prompt | New chat: empty screen, the conversation is forgotten, the model stays loaded |
| Any key, during an answer | Stops the answer |

A held key repeats. The layout is US.

When the context is full (2,048 tokens) the older half of the conversation is forgotten and the chat goes on. An answer longer than half the context ends there.

## What a failure looks like

| On screen | Meaning |
|---|---|
| The firmware's coloured square and nothing else | The firmware did not start the program. Seen on the board when `bcm2711-rpi-4-b.dtb` was missing from the card |
| "Firmware not found" on the boot diagnostics screen | `start4.elf` is not on the card: the card was not written completely or holds another image |
| Black screen after the firmware has loaded | On the owner's panel the firmware shows nothing unless `config.txt` has the three `hdmi_` lines for it (seen with the probe). For another monitor put a `#` in front of them |
| `E03 1` | The SD card could not be started or read. The release needs a card that does 1.8 V and DDR50 |
| `E03 2` | The card has no model at block 0x90000 (wrong image, or the flash did not finish) |
| `E05 n` | Expert number n could not be read from the card |
| The picture stands still, no message | A CPU fault. The release halts without a report |
| The prompt appears and typing does nothing | No keyboard was found. It must be plugged in at power-on, in a USB 2 port, without an external hub |
| The panel goes dark or flickers | Seen once when the panel's touch controller was left without a USB configuration; fixed in the driver. If it comes back, check the panel's power |

After `E03` or `E05` the program stops; power off and on to try again. The release has no checksums on what it loads, so a card that returns wrong data without an error is not noticed.

## State of the builds

| Build | On the board |
|---|---|
| Packed program at 10,430 bytes (lean card start, no checksums) | Ran: boots, 13.0 s, 43 MB/s, keyboard works, 2.7 tokens per second (photo, 2026-11-28) |
| The present 9,972 bytes (adds Esc, trimming, the name 10KILOMIND, prefetch hints; fewer start-up checks) | Not yet confirmed on the board. Passes the emulator tests |

## What is tested, and where

| Part | Tested on |
|---|---|
| Weight kernels without dot-product instructions | Emulated Cortex-A72, against the reference: exact. On the board: correct answers |
| Start, firmware calls, screen, cores, memory layout around the device hole | The board. Also QEMU's Raspberry Pi 4 model with the small model |
| Card start at 1.8 V in DDR50 | The board only. QEMU's card has no voltage switch |
| PCIe link and USB chip bring-up, keyboard behind the chip's hub | The board only. The hub code also runs against QEMU's emulated hub |
| Loading without checksums | The board, and the emulator |
| Esc, trimming at a full context | Emulator only so far |
| Speed | The board: 2.7 tokens per second |

## Memory on this board

| Range | Use |
|---|---|
| 0 - 128 MB | Program, its working memory, SD scratch area |
| 128 - 701 MiB | Shared part of the model |
| up to 948 MB | free; above it the firmware's memory with the screen |
| GB 1, 2, 4, 5, 6, 7 | Experts (5.6 GiB), then scratch memory and the key/value cache (106 MB) |
| GB 3 | 960 MB of RAM that is not used, and the devices |

The model sees one unbroken range of addresses from 16 GB upwards; the page table maps it onto these pieces.
