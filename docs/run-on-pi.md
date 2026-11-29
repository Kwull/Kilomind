# Running 10KILOMIND on the Raspberry Pi 5

**Untested on hardware.** The owner has no Raspberry Pi 5. This version is built from the same sources as the Pi 4 release and has only run in the emulator. Nothing here is confirmed on a real board: the addresses, the firmware calls, the SD controller, USB through the RP1 chip, the fan pin and every speed are taken from documentation and other projects. The release is the Pi 4 version: `run-on-pi4.md`.

`build/pi5llm-30b.img` (9.83 GiB) is the SD card image with the program and the full Qwen3-30B-A3B-Instruct-2507 model (all 128 experts per layer, 9.55 GiB). It needs the 16 GB board.

On a first try, run the probe image before this one (`probe.md`). The probe checks what this image takes for granted: that the SD card can be read after the firmware hands over, that RP1 (USB, fan) is reachable, and how the firmware has set up the address window that the USB driver relies on. `device-test.md` has the order of the tests.

## What you need

- Raspberry Pi 5 with 16 GB, Active Cooler, 5 A power supply.
- SD card with 16 GB or more.
- HDMI monitor on HDMI0 (the port next to the power connector).
- USB keyboard, wired, plugged directly into the Pi before power-on.
- Optional: Debug Probe on the 3-pin UART connector, 115200 baud. Everything on screen also goes there, and what you type there works like the keyboard.

## Steps

1. Flash `pi5llm-30b.img` with Raspberry Pi Imager ("Use custom", no OS customisation) or with `dd`.
2. Insert the card, connect monitor and keyboard, power on.

## What should happen

1. The logo 10KILOMIND at the top left. At the bottom left the size of the program file (`21572 bytes` for the plain file) and `Raspberry Pi 5, 16 GB RAM`.
2. Right of the logo the model's name and `48 layers, 128 experts (8/token), vocab 92579, ctx 2048`.
3. The expert map at the right fills with colour while the shared 590 MiB of the model load; the percentage stands in big letters at the top right. Then `loaded in ... s, ... MB/s`. At 90 MB/s this would take about 7 seconds. The real speed depends on the card state the firmware leaves, if it can be reused; the program's own card start goes up to 50 MHz, which gave 22 MB/s on the Pi 4.
4. The prompt `> `. The model file holds the state after the system prompt, so nothing is computed or read for it.
5. Type a question, press Enter. The answer appears token by token; the rate is shown at the top right; the expert map lights a cell for every expert used (orange: just read from the card, pink: was in memory). After the answer `[n tokens, x.x t/s, context a of b]` and, while experts are still missing, `[n of 6144 experts loaded]`.

While you type, the program runs the finished words of your line through the model, which also fetches the experts the question needs. When there is nothing to process it reads the remaining experts from the card, the most used ones first.

Keys are the same as on the Pi 4: Enter, Backspace, Esc at the prompt for a new chat, any key stops a running answer. When the context is full the older half of the conversation is forgotten and the chat goes on.

## If something goes wrong

| On screen | Meaning |
|---|---|
| Nothing at all | See "If nothing appears" in `probe.md` |
| `E01 not at EL2` | The firmware did not start the program at the expected CPU level |
| `E02 no model` | No model found in memory after loading |
| `E03 load failed: step 1, SD x` | The SD card could not be read |
| `E03 ... step 2` | The card has no model at block 0x90000 |
| `E03 ... step 3` | The shared part of the model has a wrong checksum |
| `E04 needs n MB of RAM` | The model does not fit into this board's RAM. The full 30B image needs the 16 GB board |
| `E05 expert n, SD x` | An expert could not be read or has a wrong checksum, also on the second try |
| `!! exception: esr .. pc .. addr ..` | A CPU fault. The three numbers say what and where |
| The prompt appears but the keyboard does nothing | The USB driver did not find or could not start the keyboard. Use the UART, and look at the probe's report |

## Program files on the card

The card's first partition (`PI5LLM`) has three copies of the program, and `config.txt` chooses one with its `kernel=` line:

| File | Bytes | What it is |
|---|---|---|
| `kernel_2712.img` | 21,572 | The program plain. Default |
| `kernel_pk.img` | 10,607 | The same, packed with its own unpacker |
| `kernel_gz.img` | 12,812 | The same, gzip. The firmware has to unpack it; whether it does that for a program that is not a Linux kernel is unknown |

To switch, put a `#` in front of the active `kernel=` line and remove the `#` in front of the one you want. `config.txt` also has a line for `kernel_probe.img`; that file is not on the present image.

## Speed to expect

Not measured. The model needs 1,098 MiB of weights per token. If the Pi 5 reads memory at 10 GB/s, the upper limit is 8.7 tokens per second. ByteShape measured 8.0 tokens per second for the same weights on a Pi 5 16 GB with llama.cpp under Linux. For comparison: the Pi 4 reads 3.5 GB/s and gives 2.7 tokens per second, 83% of its limit.
