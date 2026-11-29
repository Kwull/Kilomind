# The probe on the Raspberry Pi 4

On 2026-11-28 the owner's board turned out to be a Raspberry Pi 4 Model B with 8 GB (board revision d03115), and the project was pointed at that board. This was the first step: the same probe as for the Pi 5, built with Pi 4 addresses. Four images went to the owner's board on 2026-11-28: the first two gave a black screen, the third and fourth gave the report. Its work is done. What it measured is in `hardware-notes.md` under "Raspberry Pi 4 Model B 8 GB"; 10KILOMIND itself now runs on the board (`run-on-pi4.md`).

File: `build/kilomind-pi4-probe-card.img.xz` (1.2 MB; it is larger than the Pi 5 probe because a Pi 4 needs its firmware, `start4.elf`, on the card).

## Steps

1. Flash `kilomind-pi4-probe-card.img.xz` with Raspberry Pi Imager: "Use custom", no OS customisation. Everything on the card is erased.
2. Card into the Pi 4, the panel on HDMI0 (the micro-HDMI port next to the power connector), power on.
3. After about 70 seconds take a photo of the whole screen. The last line keeps updating; that is expected.

Optional: a 3.3 V USB serial adapter on GPIO14/15 (pins 8 and 10, ground on pin 6), 115200 baud, shows the same text.

## What to send back

The photo, and the card's brand and model.

## What the lines mean for the port

| Line starts with | Decides |
|---|---|
| `kilomind probe 1 (Pi 4) EL2 ... cpu id 410fd083` (the probe still prints the project's first name) | The program started at the right CPU level on the real firmware |
| `firmware ... board ... RAM 8 GB` | The firmware calls work; RAM size is read correctly |
| `clocks: cpu ...`, `cpu speed measured` | Top clock (1,500 or 1,800 MHz) |
| `screen 1600x720 ...` | The size and depth the firmware gives on the panel |
| `cpu features: isar0 ...` | Which instructions the engine may use. Measured on the board: 0x10000, which means CRC32 yes; dot product, AES and SHA no |
| `pcie (usb chip): status ...` | Whether the firmware leaves the link to the USB controller up. Measured: status 0, the chip is held in reset, so the program brings the link up itself |
| `sd ok, mode 1` or `mode 2`, PIO and DMA speeds | Whether the firmware's card setup can be reused and how fast the model loads. Measured: mode 2 (it cannot be reused), 11.8 MB/s at 25 MHz |
| `cores 1-3 running: 1 1 1` | The other three cores start |
| `RAM check: 8 of 8` | All of the 8 GB is reachable |
| `memory read MB/s` with 1, 2 and 4 cores | The upper limit for tokens per second on this board |

## If nothing appears

- The boot diagnostics screen with "Firmware not found" means the card was not written completely or is not the Pi 4 image.
- A black screen with the green LED blinking in a pattern is a firmware error code; count the long and short blinks.
- A black screen with a steady or dark LED: the program started but the screen request failed. A serial adapter would show how far it got. On the owner's panel this was the case until `config.txt` had the three `hdmi_` lines from Waveshare; the image has them now.

## What changed for the project on a Pi 4

The right column was written before the probe ran and is brought up to what was built and measured:

| Topic | Pi 5 (what was built) | Pi 4 |
|---|---|---|
| CPU | Cortex-A76 with dot-product instructions | Cortex-A72 without them. All four weight kernels exist a second time with widening multiplies (`NODOT`). The CPU is not the limit: 1,500 and 1,800 MHz give the same rate |
| RAM | 16 GB: the full 30B model (9.55 GiB) | 8 GB: the 30B model with 80 of 128 experts per layer (perplexity 13% worse) |
| Memory speed | about 10 GB/s assumed | 3.5 GB/s with four cores, 3.9 with one (measured) |
| Tokens per second | at most 8.7 | 2.7 measured |
| USB keyboard | xHCI inside RP1 | xHCI in a VL805 chip behind PCIe, with the program's own link bring-up and a hub inside the chip. Works on the board. The release has no serial input |
| SD card | SDHCI at a different address | Other address, and a card start of its own: 1.8 V, DDR50, 43 MB/s measured |
| Start-up | The bootloader in the EEPROM loads the program | `start4.elf` (2.3 MB, Broadcom's licence), `fixup4.dat` and `bcm2711-rpi-4-b.dtb` have to be on the card; `start4.elf` loads the program |
| Emulator | No Pi 5 model exists | QEMU has a Pi 4 model with the right CPU. It has 2 GB, no PCIe and no voltage switch on its card, so the USB chip and the card start are tested on the board |
