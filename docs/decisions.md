# Decision log

Newest last. "Owner" means the decision came from the project owner. "Design" means it was made while building and can be revisited.

| # | Date | Decision | Why | By |
|---|---|---|---|---|
| 1 | 2026-11-27 | No operating system. The Pi program is written in assembly, not C | Smallest size, full control of memory layout and cores | Owner |
| 2 | 2026-11-27 | USB keyboard and HDMI monitor | A normal desk setup with no extra hardware. Costs an xHCI driver, the largest driver in the program | Owner |
| 3 | 2026-11-27 | No online mode | Keeps network, TLS and API code out | Owner |
| 4 | 2026-11-27 | English only. The font is inside the program | Small font and keyboard table. The model's output layer shrinks about 5x when limited to ASCII tokens, which also makes replies faster | Owner |
| 5 | 2026-11-27 | Main model: Qwen3-30B-A3B-Instruct-2507, ByteShape file at 2.70 bits per weight (10.3 GB), on the 16 GB board | A mixture-of-experts model reads only about 3B of its 30B weights per token, so it is as fast as a 4B model and answers better. ByteShape measured 8.03 tokens/s on a Pi 5 16 GB with llama.cpp. The Instruct version has no thinking phase | Design |
| 6 | 2026-11-27 | The converter keeps llama.cpp's quantization formats bit for bit | No quantizer of our own to get wrong. The Pi's output can be compared with llama.cpp token by token | Design |
| 7 | 2026-11-27 | A dense model is stored as a mixture-of-experts model with one expert | One code path for both boards | Design |
| 8 | 2026-11-27 | `config.txt` carries `pciex4_reset=0`, `force_turbo=1`, `os_check=0` | The firmware keeps the PCIe link to RP1 configured, runs the CPU at top clock and skips its Linux compatibility check. All three are documented options. Each one replaces code | Design |
| 9 | 2026-11-27 | The model is on the SD card, in the same image as the program. USB NVMe is dropped | One file to flash, one device, no boot-order setup. Cost: loading is slower. 10.3 GB takes about 2 minutes at 90 MB/s and about 7 minutes at 25 MB/s, where USB NVMe would need about 35 s | Owner |
| 10 | 2026-11-27 | The firmware loads only the program. The program reads the model from a raw partition at a fixed block | A FAT32 file cannot be larger than 4 GB, and the firmware loads files into low memory, so it cannot load a 10 GB model. A fixed block needs no partition or file system code | Design |
| 11 | 2026-11-27 | First try the SD card with the setup the firmware left behind, then fall back to our own card start | The firmware has just read the program from this card, so the card may already be in a fast mode. That would make the loader tiny. Unproven until the probe runs | Design |
| 12 | 2026-11-27 | The first image is a probe that measures the unknowns | Every later choice (SD loader, USB driver, fan code, speed targets) depends on facts that only the real board can give. One run answers them together | Design |
| 13 | 2026-11-27 | 1 GB page mappings and a second, uncached view of all RAM | Almost no TLB misses when streaming weights. Framebuffer, mailbox and DMA memory need no cache maintenance code | Design |
| 14 | 2026-11-27 | No interrupts. One exception vector | Everything is polled, so there is no interrupt controller code. Faults still give a readable report | Design |
| 15 | 2026-11-28 | Screen at 16 bits per pixel by default, 32 handled | On the Pi 5 the firmware gives 16 bits unless `config.txt` says otherwise (noted in Circle's history). The program uses whatever depth the firmware reports | Design |
| 16 | 2026-11-28 | Tests run in QEMU: `raspi4b` for the whole program with Pi 4 addresses, `virt` with an SDHCI on PCI for the DMA path | QEMU has no Raspberry Pi 5 model, and its Pi SD controller has no DMA | Design |
| 17 | 2026-11-28 | Font: Spleen 8x16 | Readable, complete ASCII, BSD 2-Clause licence | Design |
| 18 | 2026-11-28 | Circle and the Linux sources are used as references for addresses and sequences. No code is copied | Circle is known to work on the Pi 5, which matters because nothing can be tested on hardware here. Circle is GPLv3, so only facts are taken from it | Design |
| 19 | 2026-11-28 | Size estimate raised from 10-14 KB to 13-18 KB | The first numbers were made before any code existed. Boot, screen and SD code are now measured | Design |

| 20 | 2026-11-28 | The engine and the terminal are tested on QEMU `virt` with `-cpu cortex-a76 -smp 4` | It has the dot-product instructions, 4 cores started by the same firmware call as on the Pi 5, a standard SD controller with DMA and room for big RAM. QEMU's Raspberry Pi 4 model has none of these | Design |
| 21 | 2026-11-28 | Matrix inputs are rounded to 8 bits per block of 256, weights keep their GGUF values | This is what llama.cpp does for these formats. Integer dot products inside a block are exact and map onto the NEON dot-product instruction | Design |
| 22 | 2026-11-28 | Codes of four sub-blocks are stored interleaved | One dot-product register then yields one sum per sub-block, so the per-sub-block scale is one vector multiply | Design |
| 23 | 2026-11-28 | Engine and reference are compared exactly on shallow cases and by tokens on full runs | Two correct implementations drift apart on deep runs because a single flipped 8-bit rounding is amplified (`test/ref_noise.py` shows the same drift between two runs of the reference) | Design |
| 24 | 2026-11-28 | The vocabulary is cut to tokens made of printable ASCII and newline: 92,579 of 151,936 | Follows from "English only". The first estimate of 30,000 tokens was wrong; the output layer shrinks by 39%, not 5x | Design |
| 25 | 2026-11-28 | The embedding table stays quantized; a row is unpacked with the row kernel on a one-hot input | Saves 0.66 GiB in the 30B file and needs no unpacking code | Design |
| 26 | 2026-11-28 | The model file has the shared part first and the experts last; experts are loaded when first needed and in the background | The chat can start after 0.6 GiB instead of 9.6 GiB. The model data cannot be compressed (2%), so reading less at start is the only way to start sooner | Design |
| 27 | 2026-11-28 | Every expert and the shared part have their own CRC-32 | A bad read is found where it happens and can be repeated | Design |
| 28 | 2026-11-28 | For big-model runs in the emulator the SD image file is the emulated RAM (private mapping) | No copy, no extra disk space, and the host only holds the pages in use. QEMU's memory modules need firmware that this setup does not have | Design |

| 29 | 2026-11-28 | USB keyboard: boot protocol, polling, one device, fixed 15 report requests on a ring | Boot protocol needs no report parsing. Polling needs no interrupt controller. Developed against QEMU's xHCI because RP1 cannot be emulated | Design |
| 30 | 2026-11-28 | The debug UART stays a second keyboard | It works without RP1 and is the way in if the USB driver fails on the real board | Design |

| 31 | 2026-11-28 | Experts are numbered by usage and stored expert 0 of every layer, then expert 1 of every layer | File order becomes order of importance, so the background loader needs no table. The program sees only a model whose experts happen to be in this order |
| 32 | 2026-11-28 | Usage statistics and quality numbers come from `tools/seqeval.py`, a NumPy tool that runs whole texts at once | The reference needs 25 s per token. The batch tool agrees with it to 1e-5 and does 16,000 tokens in 50 minutes. Text: Dolly 15k, Alpaca-cleaned, CodeAlpaca, printable ASCII only, statistics and evaluation on separate halves |
| 33 | 2026-11-28 | The key/value cache after the system prompt is stored in the model file | Without it the first prompt waits for the system prompt's experts to come from the card |
| 34 | 2026-11-28 | The magic number changes with the file format (`P5L2`) | An old image with a new program fails with "no model", not with wrong results |
| 35 | 2026-11-28 | Typed text is processed piece by piece while the user types; the last piece waits | Only the last piece can change when text is appended. The keyboard is polled between layers so typing stays smooth |
| 36 | 2026-11-28 | The 16 GB image keeps all experts and uses 8 per token | Measured on 1,630 answer positions: 6 per token costs 5% perplexity, 80 of 128 experts 13%, 64 of 128 29%. The 16 GB board has room for all, so nothing is given away |

| 37 | 2026-11-28 | Own packer with its unpacker in front of the program; the plain and the gzip file stay on the card as alternatives | 5% smaller than gzip and does not depend on the firmware's gzip support. `config.txt` chooses the file; the plain one is the default until the packed one has booted on a real board |
| 38 | 2026-11-28 | Name on screen: KILOMIND | A language model run by about ten kilobytes of program |
| 39 | 2026-11-28 | Look: fixed header with the name and a live tokens-per-second counter in 4x letters with a moving colour wave; text with a colour run inside every glyph; dimmed last line of every font pixel (scan lines); blinking block cursor | Asked for by the owner. About 700 bytes. The header is redrawn only while the program waits for input, the counter only where a digit changes, so generation speed is not touched |

| 40 | 2026-11-28 | Key/value cache in 8 bits: per head a float scale and one byte per number | Measured first with `seqeval.py`: perplexity 6.70 against 6.75, same best token in 98.2% of positions. A quarter of the traffic and memory. The query stays float |
| 41 | 2026-11-28 | Routines with the standard register frames end with a jump to shared exit code | 200 bytes for one extra jump per call; the hot kernels have no frame and are not touched |
| 42 | 2026-11-28 | The summary line after an answer no longer repeats the rate | It is in the header, large |

| 43 | 2026-11-28 | The packer uses context mixing; the unpacker may use megabytes of RAM | The owner: memory does not count, file size does. 474 bytes smaller than the LZ packer. The unpacker runs with the instruction cache on and data uncached; its time on the board is not measured (my estimate: about 1 s). If that is too long, turning the data cache on in the unpacker costs about 140 bytes |
| 44 | 2026-11-28 | No unaligned memory accesses in the unpacker | With the MMU off all memory counts as device memory and an unaligned word access faults (found in the emulator) |

| 45 | 2026-11-28 | Live expert map at the right: 48 x 128 cells of 8 x 3 pixels, lit when the engine uses the expert (pink from RAM, orange after a read from the card), fading in 15 steps of 83 ms through two 16-entry colour tables; a grey bar marks the layer in work | Asked for by the owner with a pixel layout for 1600 x 720. Cost: 952 bytes in memory, 555 on the card. The map keeps its pixel size and sits 28 pixels from the right edge below the header on any screen; the text area ends 8 pixels before it. Fading is one brightness step per tick, not a multiplication, and a cell lights when its expert is computed, not all eight at once: both are smaller |

| 46 | 2026-11-28 | At power-on the program draws the bytes of the file it was started from (`self.inc`), counts them, and shrinks the picture into the empty expert map | Asked for by the owner. The size shown is the real file size: the unpacker hands over where the packed file sits in memory and how long it is; started unpacked, the program measures itself up to a non-zero end mark. It is driven by the clock and stepped from the model load loop, so it adds no start-up time. Morph in 8 fixed steps, fade by scaling the palette index. 876 bytes in memory, 480 on the card, with the next two rows |
| 47 | 2026-11-28 | Text is double size from 1,600 pixels of screen width (was from 1,920); header letters are twice the text size and the header is 3 rows | The owner's panel is 1600 x 720 (Waveshare 10.4HP-CAPQLED). With the old rule its text was 8 x 16 pixels and the layout he specified did not fit |
| 48 | 2026-11-28 | Info line: "48 layers, 128 experts (8/token), vocab 92579, ctx 2048" | Fits the 66-column text area of the panel; the number of cores is no longer shown |

| 49 | 2026-11-28 | In the packed file every word is stored highest byte first | An instruction's opcode is in its high bits; the packer's models then see it before the operands. 450 bytes for one instruction in the unpacker |
| 50 | 2026-11-28 | Decision 41 is undone: routines end with their own exit sequences again | The owner counts bytes on the card, not in memory. Repeated identical sequences cost almost nothing under the context-mixing packer; jumps to shared code cost more. Measured: 20 bytes smaller packed, 330 bytes bigger in memory. For the same reason an instruction-level "make it shorter" pass is the wrong tool now |

| 51 | 2026-11-28 | The terminal is built from units: `tools/units.py` gives every routine and every table or string group its own section; strings and tables are placed behind the code, the font last; `src/order.txt` holds the order of the units, found by `tools/order.py` with the real packer as the judge | Proposal 1 of the demoscene research (`docs/research/`). 60 bytes on the card (10,229 -> 10,169): about 25 from grouping the data, about 35 from 2,800 tries of the order search, which had stopped improving |
| 52 | 2026-11-28 | No separate model sets for code, text and font | Proposal 2 of the research. Measured: 68 bytes less packed data, 108 bytes more unpacker. The packer can still do it (`cmpack` with three parts), the unpacker reads one part |
| 53 | 2026-11-28 | No confidence input in the mixer | Proposal 6 of the research. Five variants measured (weights chosen by count, inputs scaled by count): the same size or 30 to 200 bytes worse. The adaptive count per cell and the learned mixer already do this job |

| 54 | 2026-11-28 | The target board is now the owner's Raspberry Pi 4 with 8 GB | The first photo from the hardware showed a Pi 4 (revision d03115), and the owner chose to continue on it. Consequences: weight kernels without dot-product instructions, a model that fits 8 GB, a different USB path, firmware files on the card. `probe-pi4.md` has the table. The Pi 5 build stays in the tree |

| 55 | 2026-11-28 | Everything is drawn inside a margin of 28 pixels left and right and 24 top and bottom | The owner's panel sits in an old laptop case whose bezel hides the edges (seen on the first hardware photo) |

| 56 | 2026-11-28 | Pi 4 kernels: widening multiplies in place of the dot-product instruction, chosen at build time (`NODOT`) | The Cortex-A72 has no dot product. For 2- and 3-bit codes four products fit a 16-bit sum, so they are added there and widened once; 4- and 8-bit codes widen every pair |
| 57 | 2026-11-28 | Pi 4 memory: the model gets its own address range from 16 GB up, mapped by 1 GB blocks onto RAM GB 0, 1, 2, 4, 5, 6, 7; the model file has a gap so that the experts start on a GB boundary (`convert.py --experts-at`) | The Pi 4's RAM has the devices in the middle (GB 3). This way the engine and the loader do not change at all |
| 58 | 2026-11-28 | Pi 4 model: 30B with 80 of 128 experts per layer | Fits (5.6 GiB of experts in 6 GB); smaller ordinary models read more bytes per token and would be slower on a board whose memory bus moves 3.5 GB/s |
| 59 | 2026-11-28 | The card is switched to high-speed mode (50 MHz) when the card agrees | 11.8 MB/s measured at 25 MHz; a 6 GB model needs minutes either way |
| 60 | 2026-11-28 | Without a keyboard the terminal types demo questions | The first Pi 4 image has no working keyboard, and the owner has no serial adapter that I know of. It also makes a self-running demo |

| 61 | 2026-11-28 | The keyboard driver handles one hub between controller and keyboard | The Pi 4's USB 2 ports are behind a hub inside the VL805. Constraint C10 ("no hubs") now means: no external hubs |
| 62 | 2026-11-28 | Boot self-display removed; the load shows on the expert map and as a percentage in the header | On the real board the self-display was over almost at once and hard to see (owner). Replaces decision 46 |
| 63 | 2026-11-28 | Model name and numbers always in the header; program size, board and RAM always at the bottom left | Asked for by the owner |
| 64 | 2026-11-28 | The map's rows come from the model's expert count; resting cells show "on the card" or "in RAM" | With 80 experts per layer the lower 48 rows of a fixed 128-row map never lit up |
| 65 | 2026-11-28 | Pi 4: 1.8 V card modes with tuning, own power cycle of the card, automatic fallback to the 50 MHz mode | 22 MB/s made the full load take about 4 minutes. The fallback is there because this part cannot be tested in the emulator |
| 66 | 2026-11-28 | Pi 4 build: card start for the owner's board only (1.8 V, DDR50, no fallback) and no checksums on loaded data | Owner's choice on the way to a smaller file: 11,380 -> 10,430 bytes packed. He kept the USB keyboard, the map and the look |
| 67 | 2026-11-29 | Name 10KILOMIND; the packed Pi 4 file is exactly 10,000 bytes, enforced by the build | Owner's wish. Filler bytes make up the difference |
| 68 | 2026-11-29 | Context full: forget the older half of the conversation and go on; Esc starts a new chat | Owner's wish. Positions beyond the table are an extra rotation, so no model data changes |


## Rejected

| Option | Why not |
|---|---|
| Keyboard on GPIO (PS/2) or through a helper microcontroller | Would remove the xHCI driver, but the owner wants a plain USB keyboard |
| Helper microcontroller for an online model | Online mode is out |
| Firmware loads the model as a file | 4 GB file limit and low-memory loading |
| Bytecode interpreter for the parts that are not speed-critical | Saves 2-3 KB, makes every bug harder to find |
| Smaller font (5x7) | Saves under 0.5 KB after gzip, harder to read |
| Both boards working together | About 1.3x in theory, needs Ethernet and a protocol on both |
| Own quantization formats | Quality risk, no reference to compare with |
