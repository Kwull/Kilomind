# First tests on a Raspberry Pi 5

**Untested on hardware.** No Raspberry Pi 5 has been at hand: the owner's board is a Raspberry Pi 4, the release runs there (`run-on-pi4.md`), and work on the Pi 5 version is on hold. This file is the plan for the day a Pi 5 is available: the tests in the order to do them, with what to note after each. Stop at the first test that fails; the next build is made from what was seen.

## Files

Both are in `build/`. Checksums are in `build/SHA256SUMS`.

| File | Size | What it is |
|---|---|---|
| `pi5llm-probe.img.xz` | 100 KB (318 MB on the card) | The hardware probe: one screen of measurements |
| `pi5llm-30b.img` | 9.83 GiB | 10KILOMIND with the full Qwen3-30B-A3B-Instruct-2507 |

The terminal card holds three program files; `config.txt` on its first partition (`PI5LLM`) chooses one with the `kernel=` line:

| File | Bytes | What it is |
|---|---|---|
| `kernel_2712.img` | 21,572 | The program as it is. Default |
| `kernel_pk.img` | 10,607 | The same, packed with its own unpacker |
| `kernel_gz.img` | 12,812 | The same, gzip. The firmware has to unpack it |

To switch: put the card in a PC, open `config.txt`, put a `#` in front of the active `kernel=` line and remove the `#` in front of the one you want. `config.txt` also names `kernel_probe.img`; that file is not on the present image.

## What you need

- Raspberry Pi 5 with 16 GB, Active Cooler, 5 A power supply. The 30B image does not fit the 8 GB board (it stops with `E04`); the probe runs on both.
- SD card, 16 GB or more. Everything on it is erased.
- Any HDMI monitor on HDMI0, the port next to the power connector.
- USB keyboard, wired, plugged directly into the Pi before power-on.
- A phone for photos.
- Optional and very useful if something fails: Raspberry Pi Debug Probe on the 3-pin UART connector, 115200 baud. Everything on screen also goes there, and typing there works like the keyboard.

## Test 1: the probe (about 5 minutes)

1. Flash `pi5llm-probe.img.xz` with Raspberry Pi Imager: "Use custom", no OS customisation.
2. Card in, monitor and keyboard connected, power on.
3. Watch the fan. The last line on screen says what the program does with the fan pin: seconds 0-15 untouched, 15-30 LOW, 30-45 HIGH, after that LOW.
4. After about 70 seconds take a photo of the whole screen. On a screen lower than 1,000 pixels the probe uses its small font so that the report fits.

Note:
- The photo.
- For each fan phase: running or stopped.
- Card brand and model.

What the report decides:

| Line | Decides |
|---|---|
| `sd ok, mode 1` or `mode 2`, PIO and DMA speeds | Whether the firmware's card setup can be reused and how long the model takes to load. On the Pi 4 it could not be reused |
| `RP1 id 20001927 reachable 1`, `pcie` lines | Whether USB and fan work without PCIe setup code, and which address offset the USB driver must use |
| `usb0`, `usb1` | Which controller and port the keyboard is on |
| `memory read MB/s` with 4 cores | The real upper limit for tokens per second (10 GB/s is assumed; the Pi 4 has 3.5) |
| `cores 1-3 running` | Whether the core start call works on the real firmware |
| `screen` | What size and depth the firmware gives |

If nothing appears, see "If nothing appears" in `probe.md`.

## Test 2: the terminal, plain program (about 15 minutes)

Do this even if the probe showed problems with USB; the UART works as a keyboard.

1. Flash `pi5llm-30b.img` (Imager, "Use custom", no customisation; or `dd`). This takes several minutes.
2. Card in, power on.

What should happen, in order:

1. The logo 10KILOMIND at the top left; at the bottom left `21572 bytes` and `Raspberry Pi 5, 16 GB RAM`.
2. Right of the logo the model's name and `48 layers, 128 experts (8/token), vocab 92579, ctx 2048`.
3. The expert map at the right fills with colour while the shared part loads; the percentage stands at the top right. Then `loaded in ... s, ... MB/s`.
4. The prompt `> ` with a blinking block.
5. Type `What is the capital of France?` and Enter. Expected answer: `The capital of France is Paris.` The first answer is slow, because the experts it needs are still read from the card; cells for those light up orange in the map. Later answers light up pink.
6. Top right: tokens per second.
7. Esc at the prompt: empty screen, new chat.

Note:
- A photo after the first answer and one after a second, longer answer (for example `Explain in three sentences why the sky is blue.`).
- The `loaded in ... s, ... MB/s` line.
- The tokens-per-second number during the second answer, and after a few minutes of use (when the line `[n of 6144 experts loaded]` no longer appears and the map has no dark cells).
- Does typing feel smooth, does Backspace work, does a held key repeat.
- Fan: running or not. Is the board hot to the touch after five minutes.
- Any line starting with `E0` or `!! exception`.

Error lines:

| On screen | Meaning |
|---|---|
| `E01 not at EL2` | The firmware did not start the program at the expected CPU level |
| `E02 no model` | No model found in memory |
| `E03 load failed: step 1` | The SD card could not be read |
| `E03 ... step 2` | No model at block 0x90000 of the card (wrong image, or the flash did not finish) |
| `E03 ... step 3` | The shared part of the model has a wrong checksum |
| `E04 needs n MB of RAM` | The model does not fit this board |
| `E05 expert n` | One expert could not be read, also on the second try |
| `!! exception: esr .. pc .. addr ..` | A CPU fault; the three numbers say what and where |
| Prompt appears, keyboard dead | The USB driver did not get the keyboard going. Use the UART |

## Test 3: the packed program (5 minutes)

Only if test 2 worked.

1. In `config.txt`: `#` in front of `kernel=kernel_2712.img`, remove the `#` in front of `kernel=kernel_pk.img`.
2. Power on and measure with a stopwatch from power-on to the logo.

Expected: the same as test 2, with `10607 bytes` at the bottom left. The unpacker needs time before anything is drawn. That time is not measured on either board; on the Pi 4 the packed program runs.

Note: does it boot, and the stopwatch time compared with test 2.

## Test 4: gzip (2 minutes, optional)

Same as test 3 with `kernel=kernel_gz.img`. The size at the bottom left is `21572` again (the firmware unpacked it). If the packed program works this file is not needed.

## What I expect to be wrong

In order of likelihood, from the list of things only the board can show. The Pi 4 gives a measure: its keyboard needed three fixes that no emulator showed, and its card could not be read in the state the firmware left.

1. USB keyboard: RP1's controller differs from the emulator's, and the address offset for its memory accesses is taken from the Linux device tree, not confirmed.
2. SD card: whether the firmware's card state can be reused; if not, the program's own start gives 50 MHz at most, and a 1.8 V start for this controller is not written.
3. Screen: colour order, and the size the firmware reports. A monitor may need mode lines in `config.txt`, as the owner's panel did on the Pi 4.
4. Core start with PSCI on the real firmware.
5. Fan pin polarity.
6. Tokens per second below the estimate of at most 8.7.
