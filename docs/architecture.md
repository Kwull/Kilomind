# Architecture

Last change: 2026-11-29. The Raspberry Pi 4 build is the release and is described first in every section. Where the Pi 5 build differs, a line says so. The Pi 5 build has only run in the emulator.

## Overview

```
 SD card image (one file)
 +------------------------------+
 | partition 1, FAT32           |   read by the Pi firmware
 |   start4.elf, fixup4.dat     |   the Pi 4's own firmware
 |   bcm2711-rpi-4-b.dtb        |
 |   config.txt                 |
 |   kernel_pk.img  (program)   |   packed, with its unpacker
 +------------------------------+
 | raw data from block 0x90000  |   read by the program itself
 |   model file                 |
 +------------------------------+

 Pi 4 firmware (start4.elf)  ->  program at 0x80000, EL2, MMU off
                               |
     +----------+----------+---+------+--------------------+
     |          |          |          |                    |
 firmware    screen:     SD card    4 cores          USB keyboard
 mailbox     text, header, loader   job system       (PCIe -> VL805 -> hub -> xHCI)
             expert map                 |
                               inference engine
```

The firmware does three things for the program: it loads the program file from the FAT partition, it sets up the screen and gives a framebuffer, and it answers requests through the mailbox (board revision with the RAM size, display size, the pins of its port expander, loading the VL805's firmware). Everything else is the program.

The Pi 5 card has `config.txt`, `kernel_pk.img` and the Pi 5 device tree files; its firmware is in the board's EEPROM. The Pi 5 build also has the debug UART as a second keyboard.

## Start-up sequence

Pi 4 release:

1. `start4.elf` reads `config.txt`, loads the program file named there to 0x80000 and starts core 0 at EL2 with the MMU and caches off. Without `bcm2711-rpi-4-b.dtb` on the card the firmware does not start the program, although the program never reads that file.
2. Only with the packed file: the unpacker (`uncm.S`) runs first. It switches the instruction cache on, builds its tables in memory 2 MB above the load address, unpacks the program to 512 KB above the load address and jumps there. It hands over where the packed file is in memory and how long it is; the footer shows that length.
3. `_start` masks interrupts, sets the stack, clears the zeroed RAM area and sets up EL2 (`cpu_init`).
4. `plat_init`: one mailbox request fetches the board revision (RAM size) and the display size; a second one allocates the framebuffer.
5. `pgt_build` writes the page table, `mmu_on` enables the MMU and both caches.
6. `con_init` clears the screen and sets the margins, `logo` draws the header and fixes the place of the expert map, `footer` writes the program size, the board and its RAM at the bottom left.
7. `smp_start` starts cores 1 to 3 through the spin table at 0xd8. The entry address is written through the uncached view, because the waiting cores read it with their caches off.
8. `kbd_start` (`plat_pi4.inc`) brings up the PCIe link to the VL805 USB chip, has the firmware load that chip's firmware, and calls `usb_init`, which finds the keyboard behind the chip's internal hub.
9. `load_model`: the lean card start (`sd_init`), then the model's header. `model_info` writes the model's name and numbers into the screen header and sets the map's rows. The shared part follows in pieces of 16 MB; after each piece `load_show` updates the percentage in the big letters and lets the map fill with colour. A line `loaded in 13.0 s, 43 MB/s` ends the load.
10. `eng_init` takes the model's numbers from the header, `map_init` draws the map in its resting state, and `chat` copies the stored start state into the key/value cache and shows the prompt.

The Pi 5 build and the emulator builds have more steps, which `LEAN` removes from the release: a check that the program runs at EL2 (E01), the UART start, the request for the top CPU clock, a sanity check of the display size, the check of the model's magic number (E02) and the check that model, scratch area and cache fit into RAM (E04). On the Pi 5 cores are started with the firmware's PSCI call, and `plat_late` drives the fan pin.

The probe (`probe.S`) follows steps 3 to 5 and then runs its report stages one after another; a fault inside a stage prints the fault registers and continues with the next stage.

All code is position independent (only `adr`), so it runs at any load address that is 2 KB aligned. The packed program depends on that.

## Build flags

One source tree gives every variant. The flags are assembler symbols (`--defsym NAME=1` in the Makefile, or set in `kilomind.S`).

| Flag | Effect |
|---|---|
| `PI4` | Raspberry Pi 4: BCM2711 addresses, spin-table core start, the model view in the page table, PCIe and VL805 bring-up, right margin 64 pixels. Without `PI4`, `VIRT` or `QEMU` the target is the Pi 5 |
| `NODOT` | Weight kernels with widening multiplies in place of the dot-product instruction (Cortex-A72), with prefetch hints in the 2-bit and 3-bit kernels |
| `NOUART` | No debug UART: no output there, no input from there. `putc` is `con_putc` |
| `LEAN` | For the owner's board only: no EL check, no exception report and recovery, no hex output, no E01, E02 and E04 checks, no CPU clock request, no display size check, no status LED, no second read attempt for an expert, no path without a stored start state, no `[n of m experts loaded]` line, one legend line under the map |
| `SD_LEAN` | Card start as one straight path for the owner's board: power cycle, 1.8 V, 4 data lines, DDR50, base clock taken as 100 MHz. No PIO read path, no fallback, no reuse of the firmware's card state, no mode report. A CPU fault halts |
| `NOCRC` | No CRC-32 over the shared part or the experts |
| `SERKBD` | Keyboard bytes come from the serial line (GPIO15); no USB, PCIe or hub code. Measured variant, not on the card |
| `FONT8` | 8x8 font from `font8.inc`: 1 = high dots (same text size), 2 = square dots (half-height text). Measured variant, not used |
| `PI4EMU` | QEMU's Raspberry Pi 4 model: the card is on the other SD controller. Without `LEAN` set by hand, such a build keeps the general card start and the checks |
| `VIRT` | QEMU `virt` machine: Cortex-A76, PSCI, SDHCI and xHCI on PCI, ramfb screen. The machine the engine and the terminal are tested on |
| `QEMU` | QEMU raspi4b with Pi 4 addresses, for the probe. `PI4` sets it too, since the real board shares these addresses |
| `PRELOADED` | The model is in RAM already (the emulator puts it there); no SD or loader code |
| `FORCE_EXPERTS` | Experts used per token, in place of the number in the model file (for example 6) |
| `SD_UHS`, `SD_UHS_FORCE` | The general card start also tries the 1.8 V modes with tuning (SDR104, SDR50, SDR25) and falls back to 50 MHz. Only an emulator test build sets them; the release uses `SD_LEAN` |
| `FORCE_W`, `FORCE_H`, `SCREEN_W`, `SCREEN_H` | Screen size for emulator builds |
| `MODEL_BASE`, `VIRT_RAM_GB`, `TRACE_PREFILL` | Emulator runs with the 30B image as RAM, and the typing-ahead trace |
| `DEMO_KEYS` | Without a keyboard the terminal types three demo questions. No make target sets it any more |

`kilomind.S` sets `LEAN`, `SD_LEAN` and `NOCRC` itself when `PI4` is set and `PI4EMU` is not. The main targets:

| Target | Flags | Bytes plain / packed |
|---|---|---|
| `kilomind-pi4` (the release) | `PI4 NODOT NOUART`, and from `kilomind.S` `LEAN SD_LEAN NOCRC` | 20,960 / 9,972 |
| `kilomind-pi5` | none | 21,572 / 10,607 |
| `kilomind-pi4-ser` | `PI4 NODOT SERKBD` | 17,192 / 8,311 |
| `kilomind-pi4-f8a`, `kilomind-pi4-f8b` | release flags and `FONT8=1` or `2` | 20,204 / 9,917 and 9,913 |
| `kilomind-pi4-6` | release flags and `FORCE_EXPERTS=6` | not on the card |
| `kilomind-pi4emu`, `kilomind-pi4emu-lean` | `PI4EMU`, screen size forced; the second with `LEAN` | emulator |
| `kilomind-virt`, `kilomind-virt-sd`, `kilomind-virt-panel`, `kilomind-virt-big` and others | `VIRT` with or without `PRELOADED` | emulator |

## Memory

Physical memory on the Pi 4, as the program uses it:

| Range | Use |
|---|---|
| 0x0008_0000 + | Program image as the firmware loads it |
| after the image, 236 KB | Zeroed RAM: page table, two mailbox buffers, variables, text buffer, line and token buffers, SD descriptor table, expert bitmap, USB structures (72 KB), expert map (8 KB), the extra rotation for trimmed positions (4 KB), four 16 KB stacks |
| load address + 512 KB | Where the packed program runs (the unpacker puts it here) |
| load address + 2 MB, about 9.5 MB | The unpacker's tables. Only used during unpacking |
| 0x0200_0000 - 0x03FF_FFFF | Scratch for SD reads: the upper 16 MB are written by the SD controller (DMA); the lower 16 MB are the PIO scratch of builds that have that path |
| 0x0400_0000 + | Up to 224 scratch pages the USB controller asks for (the VL805 wants 31) |
| 128 MiB - 701 MiB | Shared part of the model (573 MiB) |
| up to 948 MB | Free; above it the firmware's memory with the framebuffer |
| GB 1, 2, 4, 5, 6, 7 | Experts (5.6 GiB), then 2 MB of scratch memory and the key/value cache (106 MB with both) |
| GB 3 | 960 MB of RAM that is not used, and the device registers from 0xC000_0000 |
| 0x6_0000_0000 | The VL805's registers, through the PCIe window the program sets up |

On the Pi 5 RAM is one piece: the model file sits from 1 GB upwards with the scratch area and the cache behind it, and device registers are at 0x10_0000_0000 and 0x1F_0000_0000 (RP1).

### Address translation

One level-1 table with 1 GB blocks (4 KB granule, 39-bit addresses, EL2):

| Entries | Mapping |
|---|---|
| 0 .. 7 | RAM, cached, 1:1 |
| 256 .. 263 | The same RAM again without caching ("uncached view", physical address + 256 GB) |
| 16 .. 22 | Pi 4 only, the model view: RAM GB 0, 1, 2, 4, 5, 6, 7 in one unbroken run of addresses from 16 GB |
| 3, 24 | Pi 4 device registers (the SoC's, and the USB chip's at 0x6_0000_0000). Pi 5: 64, 65, 124 |

1 GB blocks keep TLB misses near zero when the engine streams through GBs of weights.

The model view is the whole Pi 4 memory layout as the engine and the loader see it (decision 57). The model file starts at 16 GB + 128 MB. The converter leaves a gap behind the shared part so that the experts start exactly at the next GB of the view (`convert.py --experts-at`); the view skips RAM GB 3, where the devices are. Engine and loader work with model addresses only and are the same code on both boards.

The uncached view is for memory that something other than the CPU reads or writes: the framebuffer, the mailbox buffers, the USB structures. Data the SD controller wrote by DMA is read through the cache after the cache lines over it have been dropped (`dc ivac`); before, it was read through the uncached view. Measured on the board together with `arm_boost=1`: 43 MB/s against 40.

## Source modules

| File | Content |
|---|---|
| `defs.inc` | Board addresses, constants, layout of the variable block. Targets: Pi 5 (default), `PI4`, `VIRT`, `QEMU` |
| `boot.inc` | `_start`, `cpu_init`, `mmu_on`, `pgt_build`, `pgt_model`, exception vector and fault report, UART (`uart_init`, `uart_putc`), `delay_ms`, `LDI` macro |
| `io.inc` | Firmware mailbox (`mbox_send`) |
| `con.inc` | Console (`con_init`, `con_putc`, `draw_cell`, `con_redraw`), header (`logo`, `big_text`, `show_rate`, `show_num`, `say_at`), `cursor`, output (`putc`, `puts`, `put_hex`, `put_dec`, `kprintf`), palettes |
| `smp.inc` | `smp_start`, `secondary_entry`, `run_job` |
| `engine.inc` | The model: weight kernels, input rounding, attention with the 8-bit cache, router and experts, embedding, output layer |
| `tok.inc` | Tokenizer |
| `chat.inc` | Line input with typing-ahead (`read_line`, `prefill`, `unfeed`, `type_poll`), the conversation loop (`chat`), `new_chat`, `trim` |
| `map.inc` | Expert map (`map_init`, `map_hit`, `map_tick`, `map_cell`), `model_info`, `footer` |
| `usbkbd.inc` | USB keyboard on an xHCI controller, with one hub (`usb_init`, `usb_device`, `usb_hub`, `usb_poll`) |
| `sd.inc` | `sd_cmd`, `sd_wait`, `sd_read_dma`, `sd_read_pio`, the general `sd_init` with its fallbacks, the lean `sd_init` for the Pi 4, `crc32` |
| `load.inc` | Model loading: shared part (`load_model`), load display (`load_show`), experts on demand and in the background (`load_expert`, `load_idle`) |
| `plat_pi5.inc` | `plat_init` for both boards: RAM size and screen from the firmware. Pi 5: clocks, fan pin, keyboard start |
| `plat_pi4.inc` | Pi 4: `kbd_start` with the PCIe and VL805 bring-up |
| `plat_virt.inc` | QEMU `virt`: screen through ramfb, PCI |
| `kilomind.S` | `main`, error texts, the list of zeroed RAM areas |
| `font.inc` | The font, 1,524 bytes. `font8.inc` is the unused 8x8 option |
| `uncm.S` | The unpacker, 1,016 bytes. Not part of the program: it sits in front of the packed data in `kernel_pk.img` |
| `probe.S`, `sdprobe.inc` | The probe and its SD test stage |

Unpacked sizes by block, measured on the Pi 4 build of 2026-11-28 before the cuts: keyboard over USB with PCIe and hub about 4,400 bytes, SD about 2,200, weight kernels and `expf` 3,100, font 1,524. The plain file was about 23,500 bytes with the fast card modes and their fallbacks, 21,676 with the lean card start and no checksums, and is 20,960 now.

Conventions: x28 points at the variable block on every core and is never changed. x19-x27 are preserved by every routine, x0-x17 are not. Each routine's header comment lists inputs, outputs and what it changes.

## Screen

The firmware framebuffer is used as it comes: the display size the firmware reports, 16 bits per pixel by default (32 is handled too). On the Pi 4 the firmware shows nothing on the owner's panel unless `config.txt` sets the mode (`hdmi_group=2`, `hdmi_mode=87` and the `hdmi_timings` line from Waveshare).

Everything is drawn inside margins, because the bezel of the owner's case hides the edges: 28 pixels at the left, 24 at the top and bottom, and at the right 64 on the Pi 4 (`MARGIN_R`) and 28 elsewhere.

The text grid has 8x16 font cells, drawn `scale` times larger, with `scale = (width + 320) / 960`: double size from 1,600 pixels of width, single below. On the owner's panel that gives 94 columns and 21 rows inside the margins.

Layout of the terminal:

- Header, three text rows, never scrolled. At the left the logo 10KILOMIND in letters twice the text size, with a colour wave between blue and pink that moves while the program waits for input. Right of the logo, in text size, the model's name and under it `48 layers, 80 experts (8/token), vocab 92579, ctx 2048`. At the top right, in the big letters, tokens per second (the load percentage while the shared part loads).
- Text area at the left, 62 columns on the owner's panel. It ends 32 pixels before the expert map. A copy of the text is kept in RAM, one byte per cell; bit 7 selects the user's colour. Scrolling moves the text copy and redraws the area, so the framebuffer is never read back.
- Expert map at the right edge of the drawing area, below the header, 480 x 512 pixels, with one legend line below it (`pink RAM orange read dark SD`; two lines in builds without `LEAN`).
- Two lines at the bottom left, below the text area: the size of the program file in bytes, and `Raspberry Pi 4, 8 GB RAM`.

Text colours: every glyph has a colour run from top to bottom (ice blue to deep blue for the model, yellow to orange for the user). When a font pixel is more than one screen pixel high, its last line is dimmed, which gives scan lines. The cursor is a solid block that blinks while the program waits and stands still where the answer is about to appear.

Expert map (`map.inc`): a column per layer (up to 48, at a pitch of 10 pixels, cells 8 wide) and a row per expert of the model. The rows come from the model's expert count and share 512 pixels of height: 128 experts give cells 3 pixels high at a pitch of 4, the release's 80 experts give cells 5 high at a pitch of 6. `mapbuf` holds one byte per cell: brightness 0 to 15, and bit 7 for "was just read from the card". A resting cell is dark while its expert is on the card and lighter once it is in RAM, so the map also shows how far the background loading is. The engine calls `map_hit` for every expert it runs: the cell lights up pink if the expert was in RAM and orange if it had to be read from the card first. `map_tick`, called between layers and while the chat waits, makes every lit cell one step darker about every 83 ms. The colours are computed from five base colours. A grey bar above the map marks the layer in work.

Loading display: while the shared part loads, `load_show` lights the map's cells column by column, blue at the top to pink at the bottom, and shows the percentage where the tokens per second stand later. There is no separate boot animation: the self-display of decision 46 (`self.inc`) was removed (decision 62).

The font is Spleen 8x16, 95 glyphs, generated into `font.inc` by `tools/mkfont.py`.

## Faults and errors

Interrupts and SErrors stay masked for the whole run. The only exception that can happen is a synchronous one from the program itself. Its vector slot is at image offset 0x200.

In the Pi 4 release the handler halts, and nothing is printed. The release has two error messages: `E03 n` when loading the shared part fails (1 = the card cannot be read, 2 = no model at block 0x90000) and `E05 n` when expert n cannot be read. After either the program stops.

In the Pi 5 build and the emulator builds the handler prints ESR, PC and fault address; if a resume point is set (`V_FAULT_PC`), core 0 continues there, and other cores stop. These builds have E01 (not at EL2), E02 (no model), E03 with the step and the SD error word (step 3 = wrong checksum), E04 (the model needs more RAM than the board has) and E05 with a second read attempt before it.

## SD card

### Image layout

Built by `tools/mkimage.py`. Blocks are 512 bytes.

| Block | Content |
|---|---|
| 0 | Partition table (MBR) |
| 8192 | Partition 1: FAT32, 256 MiB, label `KILOMIND`. Pi 4 (`--board pi4`): `config.txt` (from `boot/config-pi4.txt`), `start4.elf`, `fixup4.dat`, `bcm2711-rpi-4-b.dtb`, `kernel_pk.img` (the packed program). Pi 5: `config.txt`, the device tree files, `kernel_pk.img`. A probe card has the probe under the board's default name (`kernel8.img` or `kernel_2712.img`) in place of `kernel_pk.img` |
| 0x90000 | Raw data at a fixed position. In the terminal images: the model file. In the probe images: a read-test area (header block, then pattern blocks from 0x90008 with a CRC-32) |

The firmware cannot load the model itself: a FAT32 file is limited to 4 GB, and the firmware loads files into low memory. So the firmware loads only the program, and the program reads the model from the raw partition.

Of the two program files on the Pi 4 card only the one named in `config.txt` is needed. The card then needs five files: `start4.elf`, `fixup4.dat`, `bcm2711-rpi-4-b.dtb`, `config.txt` and the program.

### The lean card start (Pi 4 release, `SD_LEAN`)

The controller is the Pi 4's EMMC2, a standard SDHCI at 0xFE34_0000. Measured on the board: a read with the controller as the firmware leaves it fails, so the program starts the card itself. `sd_init` is one straight path with no branches for other cards:

1. Card power off and signals to 3.3 V through the firmware's port expander (mailbox request; pin 6 = card power, pin 4 = 1.8 V signals). A card leaves 1.8 V signalling only through a power cycle.
2. Power on, 400 kHz, the usual start commands with "1.8 V signals wanted".
3. Command 11, clock off, both ends to 1.8 V, clock on.
4. Card address, select, four data lines.
5. Command 6 sets function group 1 to mode 4, DDR50; the controller is set to DDR50 at 50 MHz. The base clock is taken as 100 MHz, the value the firmware reported on this board.

DDR50 clocks data on both edges and needs no tuning. Measured: 43 MB/s. A card that cannot do one of the steps makes the load fail with `E03 1`; there is no fallback and no PIO path. All reads use DMA (ADMA2, 32-bit): the controller writes up to 16 MB per request into the scratch area, from where the data is copied to its place in the model view. The lean path cannot run in the emulator (QEMU's card has no command 11), so every change to it is first tested on the board.

SDR104 was tried on the board with the general card start and is not used: the controller's tuning did not finish within 40 blocks. With a base clock of 100 MHz it would give about 50 MB/s at most.

### The general card start (Pi 5 and emulator builds)

`sd.inc` has two read paths, PIO (the CPU takes every word from the controller) and DMA. Two ways to get the card ready:

- Mode 1: use the card and controller as the firmware left them. No start-up code runs. Whether this works on a Pi 5 is unknown; on the Pi 4 it does not.
- Mode 2: `sd_init` starts the card from idle: 4 data lines, 50 MHz where the card agrees, else 25 MHz. With `SD_UHS` it first tries the 1.8 V modes with tuning and starts over without them on any failure.

On the Pi 5 the controller is at 0x10_00FF_F000. A UHS start for that board is not written.

The code has no write command.

## Cores

Cores 1 to 3 are started through the spin table on the Pi 4 and with the firmware's PSCI call (`CPU_ON`) on the Pi 5 and in QEMU `virt`. Each sets up EL2 and the MMU with the same page table and then sleeps in `wfe`.

`run_job(fn)` publishes a function pointer and a job number, wakes the cores with `sev`, runs the function on core 0 as well, and waits until every core has written the job number into its done slot. The function gets its core number and picks its share of the work from that.

## The model on the Pi

The model file is described in `model-format.md`. It is made on the PC by `tools/convert.py`; the Pi program has no knowledge of any particular model.

### Engine (`engine.inc`)

One call, `eng_forward`, takes a token and runs it through all layers. `eng_logits` then gives the score of every token for the next position.

Per layer:

1. Normalise the hidden state (`rmsnorm`), round it to 8 bits per block of 256 (`quant`), and multiply it with the query, key and value matrices (`matmul`).
2. Normalise each head's query and key and rotate them for the position (`heads_norm_rope`; the rotation table comes from the model file), then rotate them once more by `ropeskip` (see "Trimming"). Keys and values then go into the cache in 8 bits.
3. Attention (`attend`): the query heads that share one key/value head are handled together, position by position, so the cache is read once. Each core takes its share of the key/value heads.
4. Output matrix, add to the hidden state.
5. Feed-forward: normalise; choose the experts (`route`: router scores, the best n, weights that add up to 1); for each chosen expert gate and up matrices, `silu(gate) x up`, down matrix; add the weighted sum to the hidden state. A dense model is a model with one expert.

Matrix times vector (`matmul`, `mm_job`): the rows are split over the cores. Each row is handled by a kernel for its storage type (`dot_t2`, `dot_t3`, `dot_t4n`, `dot_t8`). A kernel works on blocks of 256 weights and unpacks 64 codes into four registers. With the dot-product instruction (Pi 5, Cortex-A76) four of these instructions give one sum per sub-block. Without it (`NODOT`, the Pi 4's Cortex-A72) the kernels use widening multiplies: for 2-bit and 3-bit codes four products fit a 16-bit sum, so they are added there and widened once; 4-bit and 8-bit codes widen every pair. The sub-block sums are multiplied by the sub-block scales and added; once per block come the "min" part and the float factors. All integer arithmetic inside a block is exact, and both kernel sets give the same numbers as the reference. The `NODOT` 2-bit and 3-bit kernels ask for the weights ten cache lines ahead (`prfm`); the effect on the board is not measured yet.

The embedding row of a token is unpacked with the same kernels (`embed`): the kernel runs once per weight on an input that is 1 at that weight.

Scratch memory is a fixed 2 MB area behind the model; the key/value cache follows it. The cache holds one byte per number: each head's vector is stored as a float scale (largest magnitude / 127) and 128 rounded bytes (`pack_heads`), and attention reads the bytes directly (`fdot8`, `faxpy8`). For the 30B model with 2,048 tokens of context that is 104 MB in place of 403 MB.

### Tokenizer (`tok.inc`)

Text is cut into pieces by the Qwen split rule (a small state machine, `tok_piece`), each piece starts as one token per character, and the pair with the lowest rank in the merge table is merged until no pair is left (`tok_encode`). Output is a table lookup (`tok_print`).

### Chat (`chat.inc`)

`chat` copies the stored start state (the key/value cache after the system prompt) from the model file into the cache. Builds without `LEAN` run the system prompt if the file has no start state. Then it loops: read a line, tokenize it, feed it, feed the "assistant answers now" tokens, then generate: best token, print it, feed it back, until the model ends its turn or a key is pressed. After each answer it prints `[n tokens, x.x t/s, context a of b]`.

While the user types, `read_line` uses the idle time: `prefill` runs the complete pieces of the line through the model, all but the last one, because more typing can only change the tokens of the last piece (checked on 1.3 million random cases against the split rule). During that work the engine calls `type_poll` between layers, which takes typed characters in and shows them. After a Backspace `unfeed` keeps the pieces that are still valid and sets the context position back. After Enter only the rest of the line is left to process. When there is nothing to feed, `read_line` calls `load_idle`, which fetches one more expert from the card.

Keys at the prompt: printable ASCII, Backspace, Enter, and Esc. Esc calls `new_chat`: the text area is wiped and `chat` starts again from the stored start state. The model stays loaded.

### Trimming with the extra rotation

When a question or the next token of an answer does not fit into the context any more (48 tokens are kept free at its end), `trim` forgets the older half of the conversation and the chat goes on (decision 68):

- The system prompt's positions stay. Of the tokens behind them the older half is dropped: in every layer's keys and values the newer half moves down to where the conversation began, and the context position goes back by the number dropped.
- The kept keys were rotated for the positions they were computed at, and the model only sees position differences. So new tokens have to go on counting from the old positions. The rotation table in the model file ends at the context size, so the count beyond it is kept as an extra rotation, `ropeskip`: one row of cosines and sines that every new key and query is rotated by on top of the table's row for its slot. `trim` turns `ropeskip` on by the number of positions dropped, with the same `rope` routine and the table's row for that number.
- `ropeskip` starts as the table's row for position 0, which turns nothing. Until the first trim the engine's numbers are bit for bit what they were without it. It is never set back: a new chat after a trim has a gap in its positions, which changes nothing the model sees.

The same happens in the middle of an answer. An answer longer than half the context ends there, so a model that repeats itself stops. A question that alone does not fit restarts the conversation from the system prompt. Tested in the emulator (400 of 512 tokens trimmed to 243, chat continues); not yet run on the board. No model data changes, and the cost was 139 bytes packed together with Esc.

### Loading (`load.inc`)

`load_model` reads the shared part of the model file from the card (everything but the experts). `load_expert` is called by the engine before it uses an expert: if that expert is not in RAM yet, it is read (about 1.5 MB for the 30B model) and its cell in the map turns from "on the card" to "in RAM". While the program waits for a key, `load_idle` reads one further expert per turn of the wait loop, in file order: expert 0 of every layer, then expert 1 of every layer. The converter numbers a layer's experts by how often they are used, so the most used ones come first.

Builds without `NOCRC` check a CRC-32 over the shared part and one per expert; builds without `LEAN` read an expert a second time before they give up.

### USB keyboard (`usbkbd.inc`, `plat_pi4.inc`)

On the Pi 4 the USB ports belong to a VL805 chip behind a PCIe link that the firmware leaves in reset. `kbd_start` brings the link up (bridge out of reset, a 1:1 inbound window over the low 2 GB of RAM, an outbound window that puts the chip's registers at 0x6_0000_0000), sets up the bridge and the chip's configuration space, and asks the Pi's firmware through the mailbox to load the VL805's own firmware, which this board revision keeps in the boot EEPROM.

`usb_init` is a minimal xHCI host driver, polled: reset and start the controller (device context array, command ring, one event ring, the scratch pages it asks for), reset each connected port, and for the device found there: enable a slot, set its address, read the device and configuration descriptors, and choose a configuration. A device with a boot-protocol keyboard interface gets its interrupt endpoint configured and the boot protocol selected. A hub is configured, its ports are powered and reset, and the device behind it is set up with its route and, for a slow device behind a fast hub, the translating hub (`usb_hub`). One level of hub is handled: the Pi 4's USB 2 ports sit behind a hub inside the VL805. Fifteen report requests circulate on the keyboard endpoint's ring. `usb_poll` takes finished reports from the event ring, turns newly pressed keys into characters (US layout, Shift) and re-queues the request. A held key repeats after 0.4 s, then every 40 ms.

Three things the real board needed that no emulator showed: the VL805 asks for 31 scratch pages; its 64-bit registers have to be written as two 32-bit halves, because the PCIe bridge does not pass 64-bit accesses; and every device found must be given a configuration, or the panel, which is powered through its USB touch cable, goes dark.

Limits: one keyboard, plugged in at power-on, no external hubs. All controller structures are in one area that the CPU only touches through the uncached view.

On the Pi 5 the two controllers are inside RP1 (`plat_pi5.inc` tries the first, then the second), and the driver assumes that RP1 sees RAM at physical address + 0x10_0000_0000, as in the Linux device tree. Untested on hardware.

### Not written

Sampling with temperature: answers are always the most likely token.

## Build and test

`make build/kilomind-pi4-packed.img` builds the release, `make build/kilomind-pi5-packed.img` the Pi 5 version, `make` the probe. Other terminal variants are for the emulator or for measurements (see "Build flags" and the Makefile).

Probe tests (`make test`):

| Test | Machine | Checks |
|---|---|---|
| plain build | QEMU raspi4b | boot at EL2, mailbox, MMU, 16-bit screen, SD card start and PIO read with pattern check, core start, RAM check, memory read test |
| test build | QEMU raspi4b | 1920x1080 at 32 bits, a deliberate fault with recovery, scrolling |
| SD with DMA | QEMU virt + SDHCI on PCI | card start, PIO read, 16 MB ADMA2 read, CRC-32 against the value the image builder computed |

Engine and terminal tests (`make test-engine`, need the small models):

| Test | Checks |
|---|---|
| `run_tok.py` | strings through the assembly tokenizer, compared with the Python tokenizer |
| `run_engine.py`, one layer | hidden state and token scores against the reference, to 6 digits, for a 2/3-bit model and a 4-bit model |
| `run_engine.py`, generation | chat prompt, 12 generated tokens, same tokens as the reference |
| `run_kilomind.py` | the terminal answers a typed question; the expected word is in the answer |
| `run_kilomind.py --usbkbd` | a line with capitals, digits and symbols typed on an emulated USB keyboard arrives unchanged |
| `run_kilomind.py` with the packed build | the packed program unpacks itself, boots and answers |

Tests of the expert path (`make test-experts`, need the 30B GGUF file; they use its first two layers with the expert order reversed and half the experts left out):

| Test | Checks |
|---|---|
| `run_engine.py`, one layer, chat prompt | renumbered and removed experts, router rows, 8-bit cache: same best token and direction as the reference |
| `run_engine.py`, two layers, short input | exact agreement with the reference |
| `run_kilomind.py` | the terminal runs the model with the stored start state |

Run by hand, not part of a make target: the engine built with `NODOT` on an emulated Cortex-A72 (`engtest-a72`), typing-ahead with a trace build (`kilomind-virt-trace`), loading from the emulated SD card with and without checksums (`kilomind-virt-sd`, `kilomind-virt-sd-nocrc`), the keyboard behind an emulated hub, the 1600 x 720 layout (`kilomind-virt-panel`), a chat past the context limit and Esc, the Pi 4 start-up code in QEMU's Pi 4 model (`kilomind-pi4emu`, `kilomind-pi4emu-lean`), and the 30B image itself (`kilomind-virt-big`, option `--ramfile`). `worklog.md` has the results.

Most of these run on QEMU `virt` with `-cpu cortex-a76 -smp 4`. For the 30B model the SD image file itself is the emulated RAM (`run_kilomind.py --ramfile`).

What no emulator can check: the lean card start (no voltage switch in QEMU's card), the PCIe link and the VL805, the high-speed hub, speed, and everything specific to the Pi 5 (its addresses, the mailbox on real firmware, RP1, the fan pin, its SD controller).

## The packed program

Before packing, the program is laid out for the packer. `tools/units.py` cuts the sources into units (each routine and each table or string group), each in its own section; the linker script puts the boot code first, then the code units, then the data units, then the font. The order of the units is in `src/order.txt`; `tools/order.py` found it by moving single units at random and keeping a move when the real packer's estimate got smaller. The search was run again for the Pi 4 build on 2026-11-29 and gave about 100 bytes.

`tools/pack.py --filter` then prepares the image: call instructions get the target's word number in place of the distance, and every word is stored highest byte first, so that an instruction's opcode comes before its operands. `tools/cmpack.c` packs the result: every bit is predicted by several models and a model that follows the longest earlier match; their predictions are mixed by a small learned mixer and coded with a range coder. Each model looks at a chosen set of the 8 bytes before the current one; the packer picks the sets by trying all of them. The tool also repeats the unpacker's steps in C and refuses to write a file that does not unpack to the input.

`src/uncm.S` is the unpacker: 1,016 bytes in front of the packed data. It uses about 9.5 MB of RAM for its tables. It runs with the MMU off, so all its memory accesses are aligned (an unaligned word access faults in that state) and its data is uncached. The time it takes on the board was not measured.

The Makefile can ask for a fixed packed size (`PADTO_kilomind-pi4`, checked by `tools/padto.py`, filler bytes in the unpacker). It is not set: smaller is better.

## Size

2026-11-29:

| | Pi 4 release | Pi 5 version |
|---|---|---|
| Program unpacked in memory (a build step, not on the card) | 20,960 | 21,572 |
| Packed with its unpacker (`kernel_pk.img`) | 9,972: 1,016 unpacker + 8,956 packed data | 10,607: 1,016 + 9,591 |
| Zeroed working memory | 236 KB | 236 KB |

What counts is the packed size. Under this packer, repeated instruction sequences cost almost nothing and text and tables cost nearly their full size, so plain sizes are a poor guide to where packed bytes go. Measured examples: the font (1,524 bytes plain) was 543 bytes of the packed file; an 8x8 font of half the plain size saves only 55 to 59 packed bytes; the whole USB keyboard path is the difference between 9,972 and the 8,311 bytes of the serial-keyboard variant, less the small serial input code.
