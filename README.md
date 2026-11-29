# 10KILOMIND

A 30-billion-parameter language model on a Raspberry Pi 4, with no operating system, run by a program of 9,972 bytes.

[![10KILOMIND on a Toshiba T1200: three questions answered at 2.7 tokens per second, the expert map lit at the right](docs/screenshots/toshiba-hero.jpg)](https://kw.gl/posts/kilomind/)

- Blog post with the whole story: [A 30B AI in 10 KB, no OS, on a 1987 laptop](https://kw.gl/posts/kilomind/)
- Video of the machine, at 4x speed: [youtube.com/watch?v=Kc0c76VGCHE](https://www.youtube.com/watch?v=Kc0c76VGCHE)
- The keyboard, with sound: [youtube.com/shorts/cIn9e3WtNU4](https://youtube.com/shorts/cIn9e3WtNU4)

[![Video: 10KILOMIND on the Toshiba T1200, 4x speed](https://img.youtube.com/vi/Kc0c76VGCHE/maxresdefault.jpg)](https://www.youtube.com/watch?v=Kc0c76VGCHE)

10KILOMIND is a chat terminal for a local language model that runs on a Raspberry Pi with no operating system. The program is written in AArch64 assembly and its file on the SD card is 9,972 bytes. It runs Qwen3-30B-A3B-Instruct-2507 from the same card: flash one image, power on, type.

| Start-up: the map fills while the first 573 MiB load | Right after a cold boot: orange cells are experts read from the card |
|---|---|
| ![The start-up screen at 50.2 %, the expert map filling column by column](docs/screenshots/toshiba-loading.jpg) | ![Loaded in 13.0 s at 43 MB/s; the first question is being processed and orange cells show on the map](docs/screenshots/toshiba-cold-boot.jpg) |

## Status (2026-11-29)

**The Raspberry Pi 4 version is the release.** It runs on the owner's machine: a Raspberry Pi 4 Model B with 8 GB in an old Toshiba laptop case, with a Waveshare 10.4HP-CAPQLED panel (1600 x 720) and the laptop's keyboard on a Teensy 4.1 (USB).

| | Pi 4 release |
|---|---|
| Program on the card, packed with its own unpacker (`kernel_pk.img`) | 9,972 bytes |
| The program once unpacked in memory | 20,960 bytes |
| Card image | `build/kilomind-pi4-card.img`, 6.8 GiB |
| Model | Qwen3-30B-A3B-Instruct-2507 at 2.7 bits per weight, the 80 most used of 128 experts per layer, context 2,048 tokens |
| Speed, measured | 2.7 tokens per second with all experts in memory |
| Card read speed, measured | 43 MB/s (DDR50 at 1.8 V) |
| Load before the prompt, measured | 13.0 s for the shared 573 MiB of the model; the experts follow in the background |
| CPU clock | 1,800 MHz with `arm_boost=1` |

The speed is set by memory: the board gives the same 2.7 tokens per second at 1,500 MHz and at 1,800 MHz.

The 9,972-byte release runs on the board at 2.7 tokens per second. The photos above were taken with the demo build: the release with a script that types the questions by itself (`docs/demo.md`), because the keyboard controller broke before the photo session. Esc for a new chat has run on the board that way. Forgetting old turns when the context is full has only run in the emulator.

**A Raspberry Pi 5 version is built from the same sources and is untested on hardware.** The owner has no Pi 5, so this version has only run in the emulator (QEMU `virt`, Cortex-A76, 4 cores). It is 21,572 bytes plain (`build/kilomind-pi5.img`) and 10,607 bytes packed (`build/kilomind-pi5-packed.img`). Its card image `build/kilomind-pi5-card.img` holds the full model with all 128 experts per layer (9.55 GiB of model, for the 16 GB board). It keeps what the Pi 4 release dropped: the fallbacks in the card start, PIO reads, checksums, the debug UART, the exception report and the start-up checks.

Start with `docs/summary.md` for the whole picture and `docs/run-on-pi4.md` for the release.

| Image | Content | State |
|---|---|---|
| `build/kilomind-pi4-card.img` (6.8 GiB) | 10KILOMIND for the Pi 4 with the 80-expert model | Runs on the owner's board |
| `build/kilomind-pi4-probe-card.img.xz` (1.2 MB) | Hardware probe for the Pi 4 | Has run on the owner's board; its work is done |
| `build/kilomind-pi5-card.img` (9.83 GiB) | 10KILOMIND for the Pi 5 with the full model | Emulator only |
| `build/kilomind-pi5-probe-card.img.xz` (100 KB) | Hardware probe for the Pi 5 | Emulator only |

## Ready-made files

`release/pi4/` and `release/pi5/` hold the program and the boot files for each board (see `release/README.md`). The models are not in the repository. `release/pi4-demo/` is the Pi 4 release without a keyboard: it types a script of questions by itself, for photos and video (`docs/demo.md`).

## Documents

| File | Content |
|---|---|
| `docs/summary.md` | One page: what exists, the numbers, what is confirmed on the board and what is open |
| `docs/run-on-pi4.md` | The release: files on the card, what the screen shows, keys, failures |
| `docs/requirements.md` | Purpose, functional requirements, constraints, size and speed goals |
| `docs/architecture.md` | How the program is built: start-up, memory, screen, SD card, cores, engine, build flags |
| `docs/optimisation.md` | Size, start-up and speed: what was done, what was measured, what was tried and left out |
| `docs/decisions.md` | Decision log with dates and reasons |
| `docs/worklog.md` | What was done and found, in order |
| `docs/hardware-notes.md` | Addresses and hardware facts with their sources; the values measured on the Pi 4 |
| `docs/roadmap.md` | State of each part, what is open, known limits |
| `docs/model-format.md` | The model file the program reads |
| `docs/models.md` | Which model files are used, what is in them, how images are built |
| `docs/probe-pi4.md` | The probe on the Pi 4 |
| `docs/run-on-pi.md`, `docs/device-test.md`, `docs/probe.md` | The Pi 5 version: how to run it and what a first test on a board has to check. Untested on hardware |
| `docs/research/` | Research report on size tricks from the demoscene |

## Build

```
tools/get-tools.sh               # once: assembler, emulator and FAT tools into .tools/ (Debian 13, no root needed)
python3 -m venv .venv && .venv/bin/pip install numpy     # once: for the converter and the reference
make build/kilomind-pi4-packed.img   # the release: 10KILOMIND for the Pi 4, packed
make build/kilomind-pi4.img          # the unpacked program, a build step
make build/kilomind-pi5-packed.img   # the Pi 5 version, packed
make                             # the Pi 5 probe (plain, gzip and emulator builds)
make image-pi4                   # build/kilomind-pi4-probe-card.img.xz
make test                        # emulator tests of the probe
make test-engine                 # tokenizer, engine and terminal tests with the small models (needs models/)
make test-experts                # expert path with two layers of the 30B model (needs its GGUF file)
```

The host also needs `python3`, `gcc` (for the packer), `mkfs.vfat` (dosfstools), `gzip` and `xz`. Building the model images is described in `docs/models.md`.

## Layout

```
src/        assembly source for the Pi
  defs.inc      addresses, constants, variable block (targets: Pi 5, Pi 4, QEMU raspi4b, QEMU virt)
  boot.inc      entry, CPU setup, page table, exception vector, debug UART, delay
  io.inc        firmware mailbox
  con.inc       text console on the framebuffer, header with logo and rate, formatted output
  smp.inc       start of cores 1-3, job hand-out
  engine.inc    the model: weight kernels, attention, experts, one token in, scores out
  tok.inc       tokenizer
  chat.inc      line input with typing-ahead, the conversation loop, new chat, trimming
  usbkbd.inc    USB keyboard on an xHCI controller, with one hub
  map.inc       the expert map, the model line in the header, the footer
  sd.inc        SD card: commands, PIO and DMA reads, the general card start and the lean one for the Pi 4
  load.inc      model loading from the card: shared part, experts on demand, load display
  plat_pi5.inc  firmware requests for memory size and screen (both boards), Pi 5 fan pin and keyboard start
  plat_pi4.inc  Pi 4: PCIe link to the VL805 USB chip, keyboard start
  plat_virt.inc QEMU virt: screen, PCI
  kilomind.S        the terminal program
  uncm.S        the unpacker in front of the packed program
  probe.S       the probe program; sdprobe.inc its SD test
  font.inc      generated from the Spleen 8x16 font
  order.txt     order of the program's units for the packer
tools/      PC side
  convert.py    GGUF -> model file for the Pi          gguf.py, kquant.py   GGUF reading and unpacking
  seqeval.py    expert statistics, quality numbers       cmpack.c, pack.py    the packer
  units.py      cuts the program into units              order.py             searches their order for the packer
  padto.py      checks a fixed packed size if one is asked for (not used)
  ref.py        reference implementation in NumPy       mkimage.py           SD card image
  mkfont.py, trim.py, ppm2png.py, get-tools.sh
test/       emulator tests: run_qemu.py (probe), run_tok.py, run_engine.py, run_kilomind.py, ref_noise.py
boot/       config-pi4.txt, config.txt (Pi 5); firmware/ has the firmware and device tree files
third_party/  Spleen font with its licence
docs/       project documents and screenshots
models/     model files (not in version control)
```

## Licences of included files

- `third_party/spleen/`: Spleen font, BSD 2-Clause, copyright Frederic Cambus. `src/font.inc` is generated from it.
- `boot/firmware/`: device tree files from the Raspberry Pi firmware repository, GPL (see `COPYING.linux` there), and `start4.elf` and `fixup4.dat` under Broadcom's licence (`LICENCE.broadcom`). The board's firmware loads these files; they are not part of the program. The licence texts are left off the owner's card: put `LICENCE.broadcom` back on a card that is passed on.

The project's own code, tools and docs are under the MIT licence (`LICENSE`). The files listed above keep their own licences.
