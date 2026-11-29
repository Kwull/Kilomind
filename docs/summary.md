# 10KILOMIND: what exists and what is confirmed

State 2026-11-29. One page for someone who opens the project for the first time, or after a break. Details are in the other documents; each section says where.

## What it is

A chat terminal for a local language model on a Raspberry Pi with no operating system. One SD card image holds the program and the model. The program is AArch64 assembly; its packed file on the card is 9,972 bytes. The model is Qwen3-30B-A3B-Instruct-2507 at 2.7 bits per weight, English only.

The release is the version for the owner's machine: a Raspberry Pi 4 Model B with 8 GB in an old Toshiba laptop case, a Waveshare 10.4HP-CAPQLED panel (1600 x 720) and the laptop's keyboard on a Teensy 4.1. A version for the Raspberry Pi 5 is built from the same sources. The owner has no Pi 5, so that version has only run in the emulator.

## What is confirmed on the board and what is not

Confirmed on the owner's Pi 4 (2026-11-28): start from the card, screen, all four cores, the card start at 1.8 V in DDR50, staged loading, the USB keyboard behind the VL805's hub, answers from the 30B model, the packed program (at 10,430 bytes).

Not yet confirmed on the board: the present 9,972-byte build. Against the 10,430-byte one it has Esc for a new chat, forgetting of old turns when the context is full, the name 10KILOMIND, prefetch hints in the weight kernels and fewer start-up checks. It passes the emulator tests.

Untested on any hardware: everything specific to the Pi 5 (addresses, RP1, PSCI core start, fan pin, its SD controller, speed).

## Numbers

| | Pi 4 release | Pi 5 version |
|---|---|---|
| Program file, packed | 9,972 bytes (`kernel_pk.img`): 1,016 unpacker + 8,956 packed data | 10,607 bytes |
| Program once unpacked in memory | 20,960 bytes | 21,572 bytes |
| Model on the card | 80 of 128 experts per layer: 573 MiB shared part, 3,840 experts, 5.6 GiB of experts | all 128: 9.55 GiB, 590 MiB shared part, 6,144 experts of 1.49 MiB |
| Card image | `build/kilomind-pi4-card.img`, 6.8 GiB | `build/kilomind-pi5-card.img`, 9.83 GiB |
| Context | 2,048 tokens | 2,048 tokens |
| Card read speed | 43 MB/s, measured (DDR50, 1.8 V) | not measured |
| Shared part loaded, prompt appears | 13.0 s, measured | about 7 s at 90 MB/s, estimated |
| Tokens per second | 2.7 with all experts in memory, measured | at most 8.7 (1,098 MiB of weights per token at an assumed 10 GB/s), estimated |
| CPU clock | 1,800 MHz (`arm_boost=1`), measured | not measured |
| Memory read speed | 3.5 to 3.9 GB/s, measured by the probe | not measured |

On the Pi 4 the speed is set by memory: 1,500 MHz and 1,800 MHz give the same 2.7 tokens per second. In the emulator the same code runs at 0.2 to 0.5 tokens per second, which says nothing about a board.

## What was built, in the order it was built

1. Hardware probe (`probe.S`): one screen of measurements for a real board. Its runs on the Pi 4 gave the facts in `hardware-notes.md`.
2. Model tools on the PC: GGUF reader, converter to the program's own file format, a reference implementation in NumPy that the engine is tested against, a batch tool for statistics and quality numbers.
3. Inference engine in assembly: weight kernels for 2, 3, 4 and 8 bits that work on the quantized weights directly, attention, router and experts, four cores.
4. Tokenizer, chat loop, text console.
5. Loading from the SD card in stages.
6. USB keyboard driver (xHCI, boot protocol, one hub).
7. Size and start-up work: English vocabulary, quantized embedding, experts ordered by usage, stored start state, typing-ahead, 8-bit key/value cache, own packer.
8. The look: header with the logo, the model line and tokens per second in big letters, gradient text, expert map that is also the load display, footer with program size, board and RAM.
9. The Pi 4 port: kernels without dot-product instructions, a memory layout around the device hole, PCIe and VL805 bring-up, the 1.8 V card start, the 80-expert model.
10. The cut to below 10,000 bytes: card start for the owner's board only, no checksums, no debug UART, no start-up checks and reports. Esc and trimming were added in the same round.

`worklog.md` has every step with its result. `decisions.md` has 68 numbered decisions with reasons.

## Design points that everything else depends on

- **The model file carries all knowledge about the model.** Token strings, merge table, prompt tokens, rotation table, layer layout. The program has no model-specific code. Another Qwen3 model needs a conversion, not a new program. (`model-format.md`)
- **Weights are never changed.** The converter only rearranges the GGUF file's numbers. This is why the engine can be compared with the reference number by number.
- **Shared part first, experts last, most used first.** The chat starts after the shared part. Experts are read when a token first needs them and in the background while the program waits.
- **Polling only, one page table level, position-independent code.** No interrupts, no relocation. The packed program runs 512 KB above where the firmware loads it.
- **Tests compare with the reference exactly on short cases and by tokens on long ones.** A single 8-bit rounding that falls the other way is amplified over layers; two correct implementations then differ in the last digits. `test/ref_noise.py` shows it.
- **For the size on the card, regular code beats short code.** The packer predicts repeated instruction sequences almost for free. Replacing them with calls made the file bigger. (decisions 41, 50)
- **One source tree, build flags per board.** The Pi 4 release is the same source with `PI4`, `NODOT`, `NOUART` and, set in `kilomind.S` for the real board, `LEAN`, `SD_LEAN` and `NOCRC`. (`architecture.md`)

## What the release does on screen

Header: the logo 10KILOMIND, right of it the model's name and `48 layers, 80 experts (8/token), vocab 92579, ctx 2048`, and tokens per second in big letters at the top right. At the right the expert map: a column per layer, a row per expert; dark cells are on the card, lighter ones in RAM, pink ones were just used, orange ones were just read from the card. While the shared part loads, the map fills with colour and the big number is the percentage. Bottom left: the program's size in bytes and `Raspberry Pi 4, 8 GB RAM`. After each answer: `[n tokens, x.x t/s, context a of b]`.

Chat: the question runs through the model while it is typed. Esc starts a new chat. When the context is full the older half of the conversation is forgotten and the chat goes on. An answer longer than half the context ends. Any key stops an answer. (`run-on-pi4.md`)

## Things I got wrong on the way and corrected

- The board: the first photo from the hardware showed a Raspberry Pi 4, not a Pi 5.
- English vocabulary: 61% of the tokens stay, not 20%. The output layer shrinks 39%, not 5x.
- Program size: first estimate 10 to 14 KB in memory; the Pi 4 release is 21.0 KB.
- Own packer: I estimated 7.4 KB, the first one gave 10.2 KB. The second (context mixing, opcode byte first) is the one in use.
- Expert pruning: halving the experts costs 29% perplexity, not "little". Removing a quarter is about free.
- An instruction-level size pass: makes the packed file bigger, not smaller.
- Demoscene research, proposals 1, 2 and 6: the report estimated 190 to 570 bytes; measured 60. Only the layout and order search paid.
- Boot self-display: on the real board it was over almost at once and hard to see. Removed; the map shows the load.
- 8x8 font: I estimated 250 to 300 bytes saved; measured 55 to 59. Not adopted.
- Pi 4 keyboard: three faults found only on the board (8 scratch pages allowed where the controller wants 31, 64-bit register writes that the PCIe bridge does not pass, the panel's touch controller left without a USB configuration).

## Tried and not adopted

| What | Result |
|---|---|
| SDR104 card mode on the Pi 4 | The controller's tuning does not finish. DDR50 is the mode in use |
| 6 experts per token | 13% fewer bytes per token, perplexity +5%. The owner chose to stay at 8 |
| Overclock | Not done; the speed is set by memory |
| 8x8 font (test build, removed again) | 9,917 or 9,913 bytes against 9,972 |
| Keyboard on the serial line (`SERKBD`, no USB code) | 8,311 bytes packed, measured. The owner has not chosen it |
| Packed file of exactly 10,000 bytes with filler | Built on 2026-11-29, then dropped: smaller is better |

## Open

- Run the 9,972-byte build on the board: Esc, trimming at a full context, the effect of the prefetch hints on tokens per second.
- The owner's dream of about 8,000 bytes. The one measured way there is the serial keyboard (8,311).
- Answers are always the most likely token (no temperature).
- The Pi 5 version on a real board, if one is ever at hand.
- No licence chosen for the project's own code. Nothing committed to git.

## Where things are

| | |
|---|---|
| `src/` | The program. `kilomind.S` is the terminal, `probe.S` the probe, `uncm.S` the unpacker |
| `tools/` | Converter, reference, statistics, packer, image builder |
| `test/` | Emulator tests. `make test`, `make test-engine`, `make test-experts` |
| `build/kilomind-pi4-card.img`, `build/pi4-card/` | The release image; its two program files, `config.txt` and the device tree file |
| `build/kilomind-pi5-card.img` | The Pi 5 image |
| `models/` | GGUF files, usage statistics, text samples. Not for version control (10 GB) |
| `docs/run-on-pi4.md` | How to run the release |
| `docs/requirements.md`, `architecture.md`, `decisions.md` | What it must do, how it is built, why |
| `docs/optimisation.md` | Everything done and not done for size, start-up and speed, with numbers |
| `docs/hardware-notes.md` | What the board measured |
| `docs/screenshots/` | Photos of the real machine from the blog post (`toshiba-hero.jpg`, `toshiba-loading.jpg`, `toshiba-cold-boot.jpg`) and emulator screenshots with the small test model Qwen3-0.6B (`chat-emulator.png`, `mid-answer-emulator.png`, `loading-emulator.png`, `10kilomind.png`) |

Build from nothing: `tools/get-tools.sh`, a Python venv with NumPy, `make build/kilomind-pi4-packed.img`, then the commands in `models.md`.
