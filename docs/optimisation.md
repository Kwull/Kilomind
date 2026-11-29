# Size, start-up and speed: what was done and what was not

State 2026-11-29. Numbers marked "measured" for the Pi 4 come from the owner's board (Raspberry Pi 4 Model B, 8 GB, 80-expert model). Numbers for the Pi 5 are estimates; that version has only run in the emulator.

## Where it stands

| | Pi 4 release | Pi 5 version |
|---|---|---|
| Program packed, with its unpacker | 9,972 bytes | 10,607 bytes |
| Program plain | 20,960 bytes | 21,572 bytes |
| Card read speed | 43 MB/s, measured | not measured |
| Shared part of the model loaded | 573 MiB in 13.0 s, measured | 590 MiB, about 7 s at 90 MB/s, estimated |
| Tokens per second, all experts in memory | 2.7, measured | at most 8.7 at an assumed 10 GB/s |

## Program size

The owner counts the packed file on the card. The goal "below 10,000 bytes" is met with 9,972. His dream of about 8,000 is open.

### What was cut for the Pi 4 release

| Step | Packed bytes |
|---|---|
| Pi 4 terminal with everything: fast card modes with fallbacks, checksums, demo typing, debug UART, `usb:` report lines | 11,380 |
| Without demo typing and debug serial output (`NOUART`) | 11,161 |
| Card start for the owner's board only (`SD_LEAN`: 1.8 V, DDR50, no PIO, no fallback, no mode report), no checksums (`NOCRC`), USB step tracking removed, footer without the CPU clock. This build ran on the board | 10,430 |
| `LEAN`: no exception report and recovery, no hex output, no E01, E02 and E04 checks, no CPU and UART clock requests (config.txt has `force_turbo`), no screen size check, no status LED, no layer test hook, no second read attempt for an expert, no path without a stored start state, no `[n of m experts loaded]` line, one legend line, no `[context full]` message; map colours computed from five colours in place of a 32-entry table; unit order searched again (about 100 bytes). Added in the same round: Esc and trimming (139 bytes), the name 10KILOMIND, prefetch hints | 9,972 |

Removed earlier, on both boards: the boot self-display (`self.inc`, 480 packed bytes, decision 62).

A build padded with 28 filler bytes to exactly 10,000 existed on 2026-11-29 (decision 67). The owner then said that below 10,000 is as good and smaller is better; the filler is gone. The Makefile can still ask for a fixed size (`PADTO_kilomind-pi4`, `tools/padto.py`).

The Pi 5 version keeps everything in the first row of the table except demo typing, the fast card modes and the report lines: card-start fallbacks, PIO reads, checksums, debug UART, exception report, start-up checks. With the differences between the boards that makes it 635 bytes larger.

### The way to 8,000

Unpacked sizes by block, measured on the Pi 4 build before the cuts: keyboard over USB with PCIe and hub about 4,400 bytes, SD about 2,200, weight kernels and `expf` 3,100, font 1,524.

| Option | Packed size | State |
|---|---|---|
| Keyboard on the serial line in place of USB (`SERKBD`, target `kilomind-pi4-ser`): no USB, PCIe or hub code | 8,311, measured with all current cuts | The owner has not chosen it. He kept the USB keyboard when asked on 2026-11-28 |
| 8x8 font, built and measured as a test (high dots, square dots); the code is removed again | 9,917 and 9,913 | Not adopted: 55 to 59 bytes. The 8x16 glyphs pack to about a third, the 8x8 ones barely pack. My estimate had been 250 to 300 |
| Bytecode interpreter for the drivers | about 7,000: my estimate of 2026-11-28 for the Pi 5 build, with bytecode for the drivers and without the SD fallback code | Not done: every bug harder to find |

No measured option other than the serial keyboard gets near 8,000.

### What makes the program small

| Done | Effect |
|---|---|
| Own packer with context mixing (`tools/cmpack.c`, `src/uncm.S`): every bit is predicted by several models that look at chosen bytes before it, the byte's place in the 4-byte instruction and the bits so far, plus a model that follows the longest earlier match. A small mixer learns how much to trust each. The packer picks the models by trying all 255 possibilities. Memory is free, so the unpacker uses about 9.5 MB of tables | Pi 4: 20,960 bytes become 8,956, plus 1,016 bytes of unpacker. gzip gives 12,812 for the Pi 5 build against 10,607 |
| In the packed file every word is stored highest byte first, and call instructions carry absolute targets | 450 bytes for one instruction in the unpacker (decision 49) |
| The program is cut into units and their order was searched with the real packer as the judge (`tools/units.py`, `tools/order.py`, `src/order.txt`) | 60 bytes on the Pi 5 build, about 100 more on the Pi 4 build |
| Routines end with their own exit sequences, not with jumps to shared ones | 20 bytes smaller packed, 330 bigger in memory (decision 50). Under this packer regular code beats short code |
| Small routines sit in the space between the entry code and the exception vector slot | 212 bytes of padding gone |
| Only one exception vector slot is filled, and the vector table overlays the start of the program | about 2 KB of table not needed |
| The embedding table is unpacked by the weight kernel itself (run on an input with a single 1) | about 0.3 KB of code not written |
| Everything about the model is data in the model file: token strings, merge table, rotation table, prompt tokens, layer records | no table in the program except the font and a few colours |
| A dense model is a model with one expert | one code path |
| Polling only | no interrupt controller code |
| One level of page table with 1 GB blocks, and a second uncached view of RAM | page table code is about 30 instructions; little cache maintenance code |
| Position-independent code only (`adr`) | no relocation, no literal pools for addresses |
| USB: boot protocol only | no HID report parser |
| Trimming reuses `rope` and the rotation table for the extra rotation | Esc and trimming together cost 139 packed bytes; no model data changes |

| Considered, not done | Why |
|---|---|
| Separate model sets for code, text and font | 68 bytes less data, 108 bytes more unpacker (decision 52) |
| Confidence input in the mixer | Same size or 30 to 200 bytes worse (decision 53) |
| 5x7 font | Harder to read. The 8x8 font saved only 55 to 59 bytes |
| Loops in place of unrolled code in the weight kernels | Smaller, slower where the time goes |
| An instruction-level "make it shorter" pass | Makes the packed file bigger (decision 50) |

## Model size

Pi 5 image: 9.55 GiB for the full 30B model (GGUF: 9.59 GiB with the full vocabulary). Pi 4 image: the same model with the 80 most used of 128 experts per layer, 573 MiB shared part and 5.6 GiB of experts.

| Done | Effect |
|---|---|
| Vocabulary cut to printable ASCII tokens: 92,579 of 151,936 | Output layer and embedding table 39% smaller, token tables smaller |
| Embedding table kept quantized (as in the GGUF file) | 0.66 GiB smaller than unpacked floats |
| 4-bit tensors stored in 4 bits with their own kernel | 35 MB less read per token than the first version, which used a byte per weight |
| Pi 4: the 48 least used experts of every layer left out (`--keep-experts 80`) | Fits 8 GB of RAM. Measured cost on the PC: perplexity +13% (table at the end) |

| Considered, not done | Why |
|---|---|
| Compressing the model on the card | Measured: zlib and lzma save 2% on expert data |
| A smaller ordinary model for the Pi 4 | Reads more bytes per token than the pruned 30B and would be slower on a board whose memory bus moves 3.5 GB/s (decision 58) |
| Cutting the vocabulary further by word frequency | A token that is missing can make the model write something else; needs a quality check |
| Router matrices as 16-bit floats | 2% less per token, but changes weights, which the project avoids |

## Start-up time

Measured on the Pi 4, from the start of loading to the prompt:

| Card start | Speed | Shared part (573 MiB) |
|---|---|---|
| 25 MHz, 4 data lines (the probe's card start) | 11.8 MB/s | not run with the model |
| 50 MHz high-speed mode at 3.3 V | 22 MB/s | 25.9 s |
| DDR50 at 1.8 V | 40 MB/s | 13.9 s |
| DDR50, loader reads the DMA data through the cache, `arm_boost=1` | 43 MB/s | 13.0 s |

The board's EEPROM has a boot order that tries USB before the card, which adds about 25 s before any of this starts. That is a setting on the board.

| Done | Effect |
|---|---|
| File layout with the shared part first and the experts last. The chat starts when the shared part is in | Prompt after 13.0 s on the Pi 4 where reading everything takes about 2.5 minutes (computed) |
| Experts are read when a token first needs them, about 1.5 MB each | No waiting for the part of the file that a given answer does not touch |
| While the program waits for a key it reads further experts | The model fills in while the user types and reads; the map shows how far it is |
| The state after the system prompt is computed on the PC and stored in the file; the Pi copies it | No computing and no expert reads before the first prompt |
| Experts numbered by usage (16,000 tokens of English chat text) and stored expert 0 of all layers, then expert 1 of all layers | The background loader reads the most used first |
| The question is processed while it is typed | The experts it needs are fetched before Enter |
| Card at 1.8 V in DDR50 (the mode Linux uses on this board) | 43 MB/s in place of 22 |
| The data the SD controller wrote is read through the cache | Part of the step from 40 to 43 MB/s (measured together with `arm_boost=1`) |

| Tried, not adopted | Result |
|---|---|
| SDR104 on the Pi 4 | The switch to 1.8 V works and the card accepts the mode, but the controller's tuning does not finish within 40 blocks. The controller's base clock is 100 MHz, so SDR104 would give about 50 MB/s at most. The code (`SD_UHS`) stays in `sd.inc` and is not built into the release |
| Reusing the card state the firmware leaves | On the Pi 4 a read in that state fails (probe). Unknown on the Pi 5 |

In the first runs on the board, with experts still on the card, the rate shown was 0.3 tokens per second: every missing expert is a read of 1.5 MB. The full rate is reached when the map has no dark cells left.

## Speed

Per token the engine reads 1,098 MiB of weights (attention 396, router 48, output layer 81, eight experts 573).

Measured on the Pi 4:

| | Value |
|---|---|
| Memory read speed (probe) | 1 core 3,954 MB/s, 2 cores 3,813, 4 cores 3,542 |
| Upper limit from that | about 3.2 tokens per second |
| Tokens per second, all experts in memory | 2.7 (2.6 over 242 tokens in one run) |
| The same at 1,500 MHz and at 1,800 MHz (`arm_boost=1`) | 2.7 and 2.7 |

The engine uses about 83% of the measured memory bandwidth, and more CPU clock changes nothing. On this board only fewer bytes per token would raise the rate.

For the Pi 5 the same count gives at most 8.7 tokens per second at an assumed 10 GB/s. ByteShape measured 8.03 for the same weights on a Pi 5 16 GB with llama.cpp under Linux. Not measured here.

| Done | Effect |
|---|---|
| Weights stay in 2 and 3 bits and are read exactly once per token, in file order per row | Memory traffic is the model's size, nothing more |
| Codes of four sub-blocks interleaved, so one register gives four sub-block sums and the scales are applied with one vector multiply | About 55 instructions per 256 weights in the 2-bit kernel with dot product |
| Pi 4: kernels with widening multiplies in place of the dot-product instruction (`NODOT`) | Exact against the reference. The CPU is not the limit on the board |
| All matrix rows split over the four cores | 4 cores share the memory bus |
| Attention: heads that share keys and values are processed together and the groups are split over the cores | Key/value cache read once per token instead of 8 times |
| Key/value cache in 8 bits (a scale and 128 bytes per head) | A quarter of the cache traffic: at 1,000 tokens of context 49 MB per token in place of 196 MB. 104 MB of RAM in place of 403 MB. Measured on the PC: no quality loss |
| 1 GB pages | Almost no TLB misses while streaming weights |
| Vocabulary cut | Output layer 81 MiB per token instead of 134 |
| The question is processed while it is typed, piece by piece, with the keyboard polled between layers | After Enter only the last word and 5 fixed tokens are left |
| Pi 4: prefetch hints in the 2-bit and 3-bit kernels, ten cache lines ahead (2026-11-29) | Not yet measured on the board. The idea came from a comparison with github.com/alesha-pro/llm.asm; its other speed methods were in the engine already |

| Tried or considered, not adopted | Why |
|---|---|
| 6 experts per token | 13% fewer bytes per token (954 MiB). Measured on the PC: perplexity +5%, same best token as the unchanged model in 93% of positions. A program file for it was on the card for a day; the owner decided to stay at 8. The make target `kilomind-pi4-6` and the option `--experts 6` stay |
| Overclock | The owner decided against it. `arm_boost=1` (1,800 MHz, a documented setting for this board revision) is on and did not change the rate |
| Choosing the token from a small sketch of the output layer first | About 5% less per token, but can pick a different token |
| Spreading the cores' work over the memory banks | The probe on the Pi 4 showed that more cores do not read more |
| Speculative decoding | Helps dense models; little for a mixture of experts, where every guessed token pulls in other experts |

## Tools

| Done | Effect |
|---|---|
| For big-model runs the SD image file is the emulator's RAM (private mapping) | No copy of 10 GB, no extra disk space |
| QEMU `virt` with Cortex-A76, 4 cores, SD controller with DMA and xHCI for most tests; an emulated Cortex-A72 for the `NODOT` kernels; QEMU's Pi 4 model for the Pi 4 start-up | The same code paths as on the boards wherever the hardware is standard |

## Measured cost of reduced variants

`tools/seqeval.py eval`, 21 chats (2,575 tokens, 1,630 answer positions) that were not used for the usage statistics. Perplexity is on the given answers (lower is better). "Same best token" compares with the unchanged model. The sample is small: differences of 1-2% in perplexity are noise.

| Variant | Perplexity | Same best token | Gain |
|---|---|---|---|
| Unchanged: 128 experts, 8 per token | 6.75 | 100% | |
| Key/value cache in 8 bits | 6.70 | 98.2% | A quarter of the cache traffic and memory. In the engine |
| 6 experts per token | 7.12 (+5%) | 93.4% | 13% fewer bytes per token. Not used |
| 96 experts kept per layer | 6.66 | 89.3% | Model 7.3 GiB. General questions got slightly worse (Dolly 8.98 -> 9.74), code slightly better |
| 80 kept | 7.63 (+13%) | 85.2% | 6.1 GiB, fits the 8 GB board. This is the Pi 4 release |
| 64 kept | 8.73 (+29%) | 79.1% | 5.1 GiB |
| 48 kept | 12.10 (+79%) | 67.1% | 4.0 GiB |

Reading: the 8-bit cache costs nothing measurable. 6 experts per token is a small, real loss for 13% fewer bytes. Removing a quarter of the experts is about free on this text; removing more costs quality quickly. The Pi 5 image keeps all experts; the Pi 4 image keeps 80 per layer because that is what fits.
