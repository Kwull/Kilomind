# Work log

Short notes on what was done and found, newest last. Facts that later work depends on.

## 2026-11-27 / 28

- Probe image built (milestone 1). Emulator tests pass. Not run on a real Pi 5.
- Owner decision: model on the SD card, one flashable image. USB NVMe dropped.
- Owner request (night of 27/28): build the working terminal with Qwen3-30B-A3B-Instruct-2507,
  test in the emulator, make screenshots, then optimise size, start-up time and speed.
- Emulator for the engine and terminal: QEMU `virt` with `-cpu cortex-a76 -smp 4`. It has the
  dot-product instructions and the same core start call (PSCI over SMC) as the Pi 5.
  QEMU's raspi4b cannot run the engine: its Cortex-A72 has no dot-product instructions.
- `tools/ref.py`: reference implementation in NumPy, reads GGUF directly. Checked on Qwen3 0.6B
  at Q8_0, Q3_K_S and Q2_K: "What is the capital of France?" gives "The capital of France is Paris."
- `tools/kquant.py`: unpacking of Q2_K, Q3_K, Q4_K, Q5_K, Q6_K, IQ4_XS, written from llama.cpp's
  dequantize functions.
- `tools/convert.py`: GGUF to the Pi's model file. 0.6B converts in 8 s.
- ASCII-only vocabulary keeps 92,581 of 151,936 tokens (61%). An earlier estimate of 30,000 was wrong.
- The 30B file (2.70 bpw) uses: Q2_K for 28.5B weights (almost all experts), Q3_K for 2.0B,
  IQ4_XS / Q5_K / Q6_K for 0.09B (attention k and v), F32 for norms and the router.
- `src/engine.inc`: the engine in assembly. Three weight kernels: 2-bit, 3-bit, 8-bit.
  First full test: 33 prompt tokens + 8 generated in 13 s in the emulator, same tokens as the reference.
- Comparing engine and reference: shallow tests (1-2 layers, up to 4 tokens, or 1 token through all
  layers) agree to 6-7 digits. Deep multi-token runs drift apart by up to a few percent. Two correct
  runs of the reference (32-bit vs 64-bit sums) drift apart by the same amount (`test/ref_noise.py`),
  because every matrix input is rounded to 8 bits and a single flipped rounding is amplified by later
  layers. So: exact checks on shallow cases, token-level checks on full runs.
- Bug found by the emulator: the core start call used a Pi-5-only shift for the core number.
- Mixture-of-experts path checked on the first two layers of the real 30B file: matches the reference
  to 7 digits (router, 8 experts, 2-bit experts, 3-bit attention, 5-bit k/v stored as 8-bit).
- Tokenizer in assembly (`src/tok.inc`): 440 test strings (fixed, random, word-like), 0 differences
  from the Python tokenizer (`test/run_tok.py`).
- Terminal (`src/kilomind.S`, `src/chat.inc`) runs in QEMU virt with a ramfb screen and the serial port
  as keyboard (`test/run_kilomind.py`). Qwen3 0.6B: question answered correctly, 1.8 tokens/s emulated.
- The Python reference on the full 30B file: "The capital of France is Paris." (about 25 s per token).
- Full 30B converted in 3 min 14 s, written inside the SD image file at block 0x90000
  (`build/kilomind-pi5-card.img`, model part 10,471 MiB; the float32 embedding table is 758 MiB of that).
- The full 30B runs in the terminal in the emulator and gives the same answer: 7 tokens at
  0.3 tokens/s emulated. For this run the image file is the emulated machine's RAM (private mapping,
  `-object memory-backend-file,...,share=off,reserve=off`), so the model needs no copy and the host
  only keeps the pages that are used. QEMU's pc-dimm cannot be used without firmware (no ACPI).
- Makefile bug found: a variant built through a recursive make was silently the default variant.
  Each terminal variant now has its own rule.
- Sizes: terminal for the emulator 10.7 KB; for the Pi 5 with SD loader and card start 13.0 KB
  (no USB keyboard yet).
- Embedding table is no longer stored as floats. It stays quantized and one row per token is
  unpacked by running the row kernel on an input that is 1 at one weight (`embed` in engine.inc).
  30B model file: 10,471 -> 9,807 MiB. Models with tied weights need no embedding table at all.
- Dedicated kernel for GGUF IQ4_XS (4-bit numbers of a 16-value table, `dot_t4n`), checked on
  Qwen3 0.6B IQ4_XS: matches the reference to 7 digits.
- Three-turn demo with the full 30B in the emulated terminal (screenshot in docs/screenshots):
  capital of France, a haiku, why the sky is blue. All answers sensible. 0.2-0.3 tokens/s emulated;
  the host was paging the model from disk, so this says nothing about speed on a Pi.
- The model data cannot be compressed: zlib and lzma save about 2% on expert data.
- Staged loading written (not yet run on a Pi): the file now has the shared part first (about
  0.7 GB for the 30B) and the experts last. The program reads the shared part, starts the chat,
  and reads an expert (about 1.5 MB) when a token first needs it, and one after another while it
  waits for a key. Each expert has its own CRC-32.
- Sizes: Pi 5 terminal 14.3 KB with staged loading (no USB keyboard yet).
- Attention rewritten: the query heads that share a key/value head are processed together, so the
  cache is read once per token instead of once per query head (8x less traffic for the 30B), and
  the key/value heads are split over the four cores. Results unchanged.
- SD: a whole DMA transfer now has a 64 s time limit (4 s was too short for 16 MB in a slow emulator).
- Small routines moved into the space before the exception vector slot (212 bytes of padding gone).
- Bytes per token for the converted 30B: attention 396 MiB, router 48, output layer 81, experts 573
  (8) or 430 (6). Total 1,098 or 954 MiB: at most 8.7 or 10.0 tokens/s at 10 GB/s.
- USB keyboard driver (`src/usbkbd.inc`): xHCI start, one device, boot protocol, key repeat, US
  layout. Worked on the first run against QEMU's xHCI with an emulated USB keyboard: a question with
  capitals and "?" typed through it was echoed and answered. On the Pi 5 it is untested and assumes
  that RP1 sees RAM at physical address + 0x10_0000_0000 (Linux device tree); the probe's "pcie"
  lines will confirm or correct that.
- Pi 5 terminal with everything: 17.1 KB.
- Batch evaluation tool `tools/seqeval.py`: whole sequences through the GGUF model in NumPy. Agrees with
  `ref.py` to 1e-5 (0.6B, 40 tokens) and 1e-6 (30B, 2 layers).
- Expert usage of the 30B over 13,781 counted tokens (129 chats from Dolly, Alpaca-cleaned, CodeAlpaca):
  top 8 experts of a layer 18% of the calls, 16: 31%, 32: 53%, 48: 69%, 64: 80%, 80: 89%, 96: 95%,
  112: 98.7%. 75 of 6,144 never used. Saved as `models/expert-stats-30b.json`.
- Model format version 2 (`P5L2`): experts stored slot by slot and numbered by usage, per-layer expert
  size in the layer record, start state after the system prompt, optional pruning (`--keep-experts`).
- Tested with a 2-layer cut of the 30B, reversed expert order, 64 of 128 experts: engine equals the
  reference (1 layer 2e-7, 2 layers 1e-7 on a short input); loaded from the emulated SD card it writes
  exactly the same text as preloaded.
- Start state: the 0.6B terminal test gives the same answer without running the system prompt.
- The program checks that the model fits into RAM (E04). Tested with a file that claims a huge context.
- Prefill while typing with keyboard polling between layers. Tests with a trace build: 6 of 7 pieces fed
  during a pause, same answer, same context position (40); the same with a typo and 11 Backspaces.
- The stats line shows the context fill.
- The session was interrupted twice (about 04:00 and 07:50) and background jobs were lost, among them
  the quality evaluation of the reduced variants at layer 1 of 48. The 30B image was reconverted at 08:00.
- Pi 5 terminal: 17,828 bytes, 10,290 gzip.
- Quality of reduced variants measured (table in `docs/optimisation.md`, raw numbers in
  `models/expert-eval-30b.json`): 8-bit cache free, 6 experts +5% perplexity, 96 experts kept about
  free, 80 kept +13%, 64 kept +29%, 48 kept +79%.
- `make test` and `make test-engine` pass on the final build (17,828 bytes).
- Look: header with the name KILOMIND and a live t/s counter (4x letters, moving colour wave),
  colour run in every glyph, scan lines, blinking block cursor, block cursor while the model works.
  The header stays when the text scrolls (tested with 8 turns).
- Own packer: `tools/pack.py` + `src/unpack.S`. Pi 5 terminal (after shortening its messages) 18,232 -> 10,017 bytes including the
  unpacker (gzip: 10,755). The packed emulator build boots and answers; `make build/kilomind-pi5-packed.img`.
  Tried and dropped: literal contexts from neighbouring bytes, a separate model for the literal after
  a match (both made it bigger).
- 8-bit key/value cache in the engine (`pack_heads`, `fdot8`, `faxpy8`), reference and converter
  (file format `P5L3`). One-layer comparison with the reference: keys and values 1e-7, scores 2e-6.
- Size pass: shared exit sequences (25 routines), shared rate computation, shorter messages, release
  build without UART. Pi 5 terminal with the 8-bit cache and the new look: 18,372 bytes, 10,196 packed;
  release build 18,280 and 10,102. Further cuts in memory size depend on the board: the PIO read path
  and the own SD card start (about 900 bytes) can go if the probe shows they are not needed.
- Context-mixing packer (`tools/cmpack.c`) with its unpacker (`src/uncm.S`): Pi 5 terminal 18,372 ->
  9,722 bytes on the card. The C tool repeats the unpacker's steps and checks every packed file.
  The packed build boots in the emulator, also with the 30B image; a packed boot is now part of
  `make test-engine`. Tried without gain: looking 16 bytes back, separate mixer weights while a match
  runs. Asking whether 5,000 bytes is possible: no; about 7,000 with bytecode for the drivers and
  without the SD fallback code.
- Expert map (`src/map.inc`). Pi 5 terminal 18,372 -> 19,324 bytes in memory, 9,722 -> 10,277 on the
  card. Tested in the emulator with the 2-layer cut and the 30B image (screenshot
  kilomind-expert-map-30b-emulator.png). The orange "read from the card" colour has not been seen
  yet: the emulator runs with the 30B model had it in memory already.
- Boot self-display (`src/self.inc`) and the 1600 x 720 panel layout. Pi 5 terminal 19,324 -> 20,200
  bytes in memory, 10,277 -> 10,757 on the card. Emulator build with the panel's screen size:
  `make build/kilomind-virt-panel-packed.img`. Tested there (counter ends at the file size, 9,575 for that
  build) and with a model loading from the emulated SD card (display runs during the load).
- Size on the card, "needs nothing" round: 10,757 -> 10,229 bytes. Words stored highest byte first
  (-450), unpacker trimmed (-32), plain exit sequences back (-20 packed, +330 in memory), up to 11
  packer models (-13). Tried without gain: a second prediction stage, a second adaptation rate,
  absolute targets for address-forming instructions (-30 for 40 bytes of unpacker), a shared helper
  in the attention code (+10 packed).
- Demoscene research (four strands, report in `docs/research/demoscene-size-tricks.md`) and its
  proposals 1, 2 and 6 tried. Result on the card: 10,229 -> 10,169 bytes.
  1 (layout and order search): -60. 2 (separate parts): -68 data, +108 unpacker, not used.
  6 (confidence input): no variant helped. A font context 16 bytes back: -3, not used.
  The research estimated 190-570 bytes for the three together; the real figure is 60.
- First photo from hardware: the board is a Raspberry Pi 4 Model B 8 GB, not a Pi 5. Its bootloader read
  our config.txt and stopped with "Firmware not found" (a Pi 4 needs start4.elf on the card). Nothing of
  the program ran. The owner decided to continue on the Pi 4.
- Pi 4 probe: target `--defsym PI4=1`, image `build/kilomind-pi4-probe-card.img.xz` (`make image-pi4`) with the Pi 4
  firmware files. One new stage prints the CPU feature registers and the state of the PCIe link to the
  USB chip. Runs in QEMU raspi4b (there the SD, PCIe and memory stages fail as expected: the emulator
  has no card on that controller, no PCIe and 2 GB).
- Pi 4 probe, first two runs on the board: the firmware (start4.elf) loads, then the screen is black,
  no rainbow splash (video from the owner). Second image added LED progress codes, a second screen
  request at 32 bits, and config changes; still black, LED not yet reported. Waveshare's page for the
  panel says the resolution must be set by hand on the Pi (hdmi_group=2, hdmi_mode=87, hdmi_timings=...),
  so the third image has those lines in config.txt.
- Third Pi 4 probe image (display mode lines from Waveshare in config.txt): the probe runs on the real
  board. Results are in `hardware-notes.md` under "Raspberry Pi 4 Model B 8 GB". Two defects found:
  cores 1-3 did not start (spin table write stayed in the cache; fixed), and the screen edges are
  behind the bezel of the owner's case.
- Margins: everything is drawn inside 28 pixels left and right and 24 top and bottom (`MARGIN_X`,
  `MARGIN_Y` in con.inc). The probe draws a thin frame at that border. The terminal's layout was
  refitted: map directly under the header, labels directly under the map.
- Fourth Pi 4 probe run on the board: all four cores run, memory read 3.5-3.9 GB/s in total whatever
  the number of cores, the margin frame is fully visible. The probe's work on this board is done.
- Pi 4 port, steps 1 to 4: kernels without dot product (exact against the reference on an emulated
  Cortex-A72), Pi 4 target for the terminal (`make build/kilomind-pi4.img`, 21,984 bytes; packed 10,700),
  model view in the page table, converter option `--experts-at`, 50 MHz card mode, demo typing,
  image `build/kilomind-pi4-card.img` with the 80-expert model. In QEMU's Pi 4 model the terminal boots
  from the card with the small model and answers, also packed.
- Pi 4 USB, part of step 5: PCIe link and VL805 bring-up written (untestable in emulators); its
  result is printed as a `usb:` line. Found in the owner's bootloader log: the USB 2 ports sit behind
  a hub inside the VL805, so the keyboard driver needs hub support before any keyboard can work.
- Hub support in the keyboard driver (`usb_hub`): configure the hub, power and reset its ports, set up
  the device behind it with its route and, for a slow device behind a fast hub, the translating hub.
  Tested in QEMU with an emulated hub (typed line arrives unchanged) and without (as before).
- The 80-expert model file answers correctly in the emulator ("The capital of France is Paris.", the
  sky sentence), so pruning, the gap before the experts and the start state for the pruned model work.
- **First run of KILOMIND on real hardware** (the owner's Raspberry Pi 4, 2026-11-28): boots, loads the
  shared part in 25.9 s at 22 MB/s (the 50 MHz card mode works), types the demo question and answers
  "The capital of France is Paris." with the 80-expert 30B model. PCIe link up (status b0), VL805
  found (34831106), xHCI answers (01000020), but no keyboard found. Rate shown 0.3 t/s while experts
  were still coming from the card (2,002 of 3,840 loaded).
- Keyboard: the owner's keyboard is a Teensy 4.1 with the laptop-keyboard-controller firmware (a
  high-speed composite HID device). Added step tracking to the keyboard set-up (`USTEP`, shown in the
  `usb:` lines) and removed the limit of 8 scratch pages for the controller (now up to 224).
- Second run with step tracking: `steps 01030405 code 0 scratch 31`. The controller wants 31 scratch
  pages (the old limit of 8 was the first failure). With that fixed, the first command (enable slot)
  times out. Cause assumed: 64-bit writes to the controller's registers; the driver now writes them as
  two 32-bit halves (`W64`). Not yet confirmed on the board.
- Third run: `kbd 1`, steps `08090a0b`. The keyboard (Teensy 4.1 behind the VL805's hub) works on the
  real board; the owner typed on it. The 32-bit register writes were the fix. Open on the owner's side:
  the panel went dark and flickers after he connected one of its USB cables to the Pi (most likely
  power, not the program).
- With the keyboard working the owner's screen went dark and only flashed up now and then, with the
  panel powered as before (through its USB touch cable from the Pi, official power supply). Assumed
  cause: the driver gave the panel's touch controller an address and left it without a configuration,
  a state in which a device may draw little current. The driver now chooses a configuration for every
  device it finds. Not yet confirmed on the board.
- Confirmed on the board: with a configuration chosen for every USB device, the panel's picture is
  stable again and the keyboard works. KILOMIND now runs on the owner's Pi 4 with his own keyboard
  and screen. Still to measure: tokens per second once all experts are in memory.
- Measured by the owner on the Pi 4 with all experts in memory: **2.7 tokens per second** (80-expert
  30B model). The memory bus allows about 3.
- After the owner's first session at the machine (2026-11-28):
  - Boot self-display removed (`self.inc`): on the real board it was over almost at once and hard to
    see, and for the rest of the load the screen showed only a line of text.
  - Loading now shows on the expert map: it fills with colour column by column while the shared part
    is read, and the percentage stands in the big letters at the top right (`load_show`).
  - Header: the model's name and numbers stand right of the logo all the time (`model_info`).
    Footer at the bottom left: size of the program file, board and RAM (`footer`).
  - Expert map: the rows now come from the model's number of experts and share 512 pixels, so the
    80-expert model fills the map (cells 8 x 5 at a pitch of 6). A cell is dark while its expert is
    on the card and lighter once it is in RAM, so the map also shows how far the background loading is.
  - The line after each answer has the answer's tokens per second.
  - The two `usb:` debug lines are gone.
  - Faster card modes on the Pi 4 (`SD_UHS` in `sd.inc`): card power off and on through the firmware's
    port expander (pin 6), 1.8 V signals (command 11, pin 4 of the expander, the controller's 1.8 V
    bit), then SDR104, SDR50 or SDR25 by command 6, tuning with command 19. The controller's base
    clock is asked from the firmware (clock 12). Any failure on this way starts the card again in the
    plain 50 MHz mode; a wrong checksum or read error later does the same. The line `loaded in ...`
    names the mode, the clock and, in brackets, why a fast mode was not used (0 = it is used,
    8 = voltage switch, 9 = tuning, 10 = the card said no, 11 = read errors, 12 = data lines stayed low).
    In the emulator only the fallback can be tested: QEMU's card has no command 11 and its controller
    does not answer the tuning command. **Not yet run on the board.**
- Owner's decision 2026-11-28: work continues on the Raspberry Pi 4 only; the Pi 5 build is on hold
  (it still builds and passes the emulator tests).
- Tests after these changes: `make test`, `test-engine`, `test-experts` pass; load from the emulated
  card at 1600 x 720 passes; QEMU's Pi 4 model loads and answers; the forced fast-mode build falls back
  to the plain mode after the failed tuning and loads (`(9)`). Pi 4 program: 23,5xx bytes plain,
  11,2xx packed (the fast card mode costs about 500 bytes plain).
- First run of the fast card mode on the board: `card mode 1 at 50 MHz (9)`, 22 MB/s. The switch to
  1.8 V works and the card accepts a fast mode; the tuning failed; the fallback to 50 MHz works.
  Answer speed in that run: 2.6 t/s over 242 tokens.
- Changes after it: tuning done the way the Linux driver does it (only the "block arrived" status
  recorded while tuning, 1 ms between blocks, block size word 0x7040); a second level between SDR104
  and the plain mode: DDR50 (50 MHz on both clock edges, no tuning). The `loaded` line now ends
  `mode M, F MHz (step/tuning/base)`: mode 4 = DDR50; tuning = reason (1 no block, 2 not finished,
  3 no result) and blocks tried << 8; base = the controller's base clock in MHz from the firmware.
- Screen: right margin 64 pixels on the Pi 4 (the owner's panel sits to the right in its case and the
  map was cut), 32 pixels between text and map (was 8), map labels start at the map's left edge.
- Second run of the fast card mode on the board: `loaded in 13.9 s, 40 MB/s, mode 4, 50 MHz
  (9/00002802/100)`. DDR50 at 1.8 V works: 40 MB/s, the shared part in 13.9 s (was 25.9 s at 22 MB/s).
  SDR104 tuning still fails: the controller has not finished after 40 blocks. The controller's base
  clock is 100 MHz, so SDR104 could give at most about 50 MB/s without raising that clock. With the
  right margin of 64 pixels the map, the rate and the labels are fully visible in the owner's case.
- Asked for more card speed and more tokens per second (2026-11-28). Assessment: DDR50 is the fastest
  mode the Pi 4's SD controller is used with (Linux runs the same mode on this board), so the
  interface stays at about 40 MB/s. At 2.6-2.7 t/s the engine uses about 83% of the measured memory
  bandwidth (3.5 GB/s over 1,098 MiB per token allows 3.2 t/s). Done:
  - Loader: the piece the controller wrote into RAM is now read through the cache (after `dc ivac`
    over it) and no longer through the uncached view. Expected gain: up to 10% load speed. Not yet
    measured on the board.
  - `config-pi4.txt`: `arm_boost=1` (1.8 GHz in place of 1.5 on this board revision). The footer
    shows the CPU clock the firmware reports.
  - `kernel8_6.img`: the same program with 6 experts per token (13% fewer bytes per token; measured
    cost earlier: perplexity +5%, same best token in 93% of positions).
- Measured on the board with the cached loader and `arm_boost=1`: shared part in 13.0 s at 43 MB/s
  (was 13.9 s, 40 MB/s); the footer reads CPU 1800 MHz; answers at 2.7 t/s (19 and 17 tokens), the
  same as at 1500 MHz. So the engine is limited by memory, not by the CPU: more CPU clock or faster
  kernels will not raise tokens per second; only fewer bytes read per token will.
- Owner's decision 2026-11-28: no 6-experts-per-token kernel and no overclock. The Pi 4 stays at 8 experts per token, 1800 MHz (arm_boost), 2.7 t/s, 43 MB/s. kernel8_6.img removed from the card files; the make target kilomind-pi4-6 stays.
- Size goal 8,000 bytes packed for the Pi 4 (2026-11-28). Start: 11,380. Without demo typing and
  debug serial output (now the Pi 4 default flags): 11,161. Measured variant `kilomind-pi4-ser`
  (`SERKBD`: keyboard bytes arrive on the serial line GPIO15, no USB, PCIe or hub code): 9,330.
  Unpacked sizes by block (Pi 4): keyboard over USB with PCIe and hub about 4,400 bytes, SD about
  2,200, weight kernels and exp 3,100, font 1,524. Waiting for the owner's choice of what to give up.
- Owner's choice for the size goal: keep the USB keyboard; cut the SD code and the checksums.
  Pi 4 build (`SD_LEAN`, `NOCRC`, set in `kilomind.S` for the real board): the card start is one straight
  path (power cycle, 1.8 V, 4 lines, DDR50, base clock taken as 100 MHz), no PIO, no fallback, no
  mode report; no CRC over the shared part or the experts (read errors the controller reports are
  still retried). USB step tracking and the `V_UD` stores removed (their report lines were gone).
  Footer without the CPU clock. Result: 21,676 bytes plain, **10,430 packed** (was 11,380).
  Emulator: keyboard, keyboard behind a hub and loading without checksums pass. The lean card start
  itself cannot run in the emulator (no voltage-switch command there): first test is on the board.
- Card for the Pi 4 reduced to what is needed (owner's wish): start4.elf, fixup4.dat, config.txt, kernel8.img, kernel_pk.img. Device tree, Bluetooth overlay, licence texts and the UART lines in config.txt removed. Booting without the device tree is not yet confirmed on the board.
- On the board: without bcm2711-rpi-4-b.dtb the firmware stays at its coloured test picture and does not start the program (owner's report; cause assumed, he removed several files at once). The device tree file is back on the card.
- Confirmed on the board (photo): with the device tree file back, the packed program (footer: 10430 bytes) boots, the reduced card start loads the shared part in 13.0 s at 43 MB/s, the keyboard works, answers at 2.7 t/s. First run of the packed file and of the lean SD path on real hardware.
- 2026-11-29: the program is now called **10KILOMIND** and its packed Pi 4 file is **exactly 10,000
  bytes** (9,972 of program and unpacker, 28 filler bytes; `PADTO_kilomind-pi4` in the Makefile fails the
  build when the size is not 10,000 and names the filler count to set). Plain file: 20,960 bytes.
  - New: Esc at the prompt starts a new chat on an empty screen (`new_chat`). When the context is
    full the older half of the conversation is forgotten and the chat goes on (`trim`): the kept
    keys and values move down in every layer; positions go on counting, and since the position
    table ends at the context size the count beyond it is an extra rotation (`ropeskip`) applied on
    top of the table's row (`rope` used a second time; with nothing dropped it is the identity and
    the engine's numbers are bit-for-bit as before). The same happens in the middle of an answer; an
    answer longer than half the context ends there, so a model that repeats itself stops.
    Cost of both: 139 bytes packed.
  - Removed for the real board (`LEAN`, `SD_LEAN`): exception report and recovery, hex output,
    E01/E02/E04 checks, the CPU and UART clock requests (config.txt has `force_turbo`), the screen
    size sanity check, the status LED, the layer test hook, the second read attempt for an expert,
    the path without a stored start state, the `[n of m experts loaded]` line (the map shows it),
    the first legend line, the `[context full]` message. Map colours are computed from five colours
    in place of a 32-entry table. `putc` is `con_putc` when there is no UART.
  - Unit order searched again for the Pi 4 build (`tools/order.py`; fixed its use of the packer's
    one-part file form): about 100 bytes.
  - Prefetch hints in the 2-bit and 3-bit kernels of the Cortex-A72 build (10 cache lines ahead).
    Idea checked against github.com/alesha-pro/llm.asm (x86-64, Qwen3-0.6B in 8 bits): its other
    speed methods (8-bit activations, block scales, attention heads in parallel, contiguous cache)
    are in the engine already; next-row prefetch was the one missing. Effect on the board not yet measured.
  - Tests: engine against the reference (A76 and A72 builds) pass; chat past the context limit in
    the emulator (400 of 512 -> trimmed to 243, chat continues); Esc gives a new chat; trimmed
    start-up code runs in QEMU's Pi 4 model (`kilomind-pi4emu-lean`). Not run on the board yet.
- Owner 2026-11-29: below 10,000 is as good as exactly 10,000, smaller is better, the dream is 8k. Filler removed: packed Pi 4 file 9,972 bytes. Measured with all current cuts: the serial-keyboard variant (kilomind-pi4-ser, no USB code) is 8,311 bytes packed.
- 8 x 8 font tried as a build option (FONT8=1 high dots, FONT8=2 square dots; font8.inc from the public-domain font8x8). Real packed sizes for the Pi 4: 9,917 and 9,913 against 9,972, so only 55 to 59 bytes saved, not the 250 to 300 I had estimated: the 8 x 16 glyphs pack to about a third, the 8 x 8 ones barely pack. Pictures in docs/screenshots/font-*.png. Not adopted.
- Owner 2026-11-29: the 9,972-byte packed Pi 4 program is the release. The Pi 5 version is taken off
  hold: built from the same sources (`kilomind-pi5.img` 21,572 bytes plain, `kilomind-pi5-packed.img` 10,607
  packed), written into `build/kilomind-pi5-card.img` (full 128-expert model) and `build/pi5-card/`. It has
  everything the Pi 4 release has on screen and in the chat, and keeps the card fallbacks, checksums,
  debug UART and start-up checks, because it has never run on a real Pi 5 and the owner has none.
- 2026-11-29: docs brought to the current state (README, summary, requirements, architecture, optimisation, roadmap, run-on-pi4, and the Pi 5 documents marked untested on hardware). Corrections found on the way: the Pi 4 model's shared part is 573 MiB (591 was the Pi 5 model's); config-pi4.txt now starts the packed file by default (mkimage writes kernel8.img for a card without it, such as the probe); build/pi4-card has all six boot files; stale comments fixed. Full emulator suites pass on the final sources (make test, test-engine, test-experts, hub keyboard, card load).
- release/ added to the repository: program and boot files for both boards, SHA256SUMS, 'make release'. Models stay out. Two local commits on main; push to github.com/Kwull/Kilomind is blocked here (no credentials on this machine).
- Owner 2026-11-29: the unpacked program is a build step, not a deliverable. Cards and `release/`
  now hold the packed program only (`kernel_pk.img`); `kernel8.img` and `kernel_2712.img` are gone
  from the terminal cards, from `release/` and from both `config.txt` files. `tools/mkimage.py`
  takes `--kernel-packed` for a terminal card; `--kernel` alone is for the probe, which is not
  packed, and puts its file name into `config.txt`. The Pi 5 device-test loses its separate
  "packed" and "gzip" tests: the packed file is what test 2 runs.
- 2026-11-29: the working name is gone from the repository: card images are kilomind-pi4-card.img, kilomind-pi5-card.img and kilomind-pi5-probe-card.img, the boot partition's label is KILOMIND, the probe calls itself 'kilomind probe'. The model file's magic numbers (P5L3, P5LT) stay: changing them would make the model on existing cards unreadable.
- 2026-11-29: names follow one convention. Program builds: kilomind-pi4(.img, -packed.img), kilomind-pi5, kilomind-virt* (were term-*). Card images: kilomind-pi4-card.img, kilomind-pi5-card.img, kilomind-pi4-probe-card.img, kilomind-pi5-probe-card.img. Main source src/kilomind.S (was term.S), test driver test/run_kilomind.py. MIT licence added (LICENSE). All three test suites pass under the new names; sizes unchanged.
- 2026-11-29: repository cleaned on the owner's decision: 18 outdated screenshots removed (kept: 10kilomind.png and chat-emulator.png, the former font-now-8x16.png), the unused Bluetooth overlay, FIRMWARE_REF and tools/sizes.py removed, the 8 x 8 font and its build switch removed again. docs/research stays (the owner plans a blog post). Not touched: the firmware files that exist in both boot/firmware and release, and the SDR104 card code.
- Owner's report 2026-11-29: the build with the prefetch hints runs on the board at the same 2.7 t/s. The hints do not help on the Cortex-A72 for this workload. This is also the first report that the 9,972-byte build runs on the board.
- 2026-11-29: docs/research tidied: a README with an index of the files and the measured outcome of each of the nine proposals; a dated note at the top of the report. The report and the four source notes are otherwise unchanged.
- 2026-11-29: the four source notes under docs/research/notes are removed on the owner's decision; the report and the new README stay.
- 2026-11-29: the owner's keyboard controller (Teensy) is broken; the Pi 4 works. Demo build for
  photos and video (`kilomind-pi4-demo`, flags `DEMO_KEYS` and `DEMO_BYTES=9972`): the program types
  a script by itself (`demo_getkey`): one question right after the start (slow, experts from the
  card), a wait until every expert is in RAM, then a loop of Esc, four questions, Esc, a code
  question, with 16 s pauses. The bottom line shows 9972, the release program's size; the demo file
  is 10,314 bytes packed. No rate is shown after the first token alone in this build. Files in
  `release/pi4-demo/`, guide in `docs/demo.md`. Emulator: the script runs through (small model from
  the emulated card, Esc and trimming included). Not yet run on the board. The release program is
  unchanged at 9,972 bytes.
- 2026-11-29: emulator screenshots refreshed (docs/screenshots: chat, mid-answer, loading), all with the small Qwen3-0.6B test model. A run of the real 30B card image as emulated RAM did not finish one answer in 100 minutes on this machine (4.6 GB of memory free for an 8 GB guest), so there is no emulator picture of the 30B model in the current look; that picture has to come from the real machine.
- 2026-11-29: the first demo file did not start on the board (the firmware's coloured square stayed).
  Cause: in the Makefile the demo target stood above the line that set `PI4FLAGS`, so the flags were
  empty and the "Pi 4 demo" was a Pi 5 build, which halts on a Pi 4 before it draws. `PI4FLAGS` is
  now set at the top of the Makefile. The demo is 10,314 bytes packed. Checked this time in QEMU's
  Pi 4 model with the packed twin (`kilomind-pi4emu-demo`): it unpacks, shows `9972 bytes` and
  `Raspberry Pi 4`, loads the model and types its first question by itself. Lesson: a build for the
  board gets one run in the Pi 4 emulator before it is handed over.
- 2026-11-29: the owner's blog post is out (https://kw.gl/posts/kilomind/). README opens with its hero photo, links to the post and the videos (youtube Kc0c76VGCHE, shorts cIn9e3WtNU4) and two more photos of the real screen; the three photos are in docs/screenshots (toshiba-*.jpg). The photos show the demo build running on the board: first confirmation that it and Esc work there.
- 2026-11-30: two more demo builds for the Pi 4 (docs/demo.md).
  - Demo 2, self-talk (`DEMO_SELF`, `kilomind-pi4-selftalk`, 7,632 bytes packed): the model writes the
    user's turn itself (`self_gen`, `sample`) and answers it. No USB code, no line editing, no
    typing-ahead, no tokenizer encoder, no trimming. Own unit order (`src/order-selftalk.txt`).
  - The first version on the board asked the same question again and again and the same at every
    boot. Two causes: the random state was seeded once from the timer and passed through a plain
    xorshift, whose first outputs barely differ for seeds that differ in their low bits; and inside
    a dialog the model copies the previous question. Now: the state is mixed with the timer at
    every draw, multiplied by an odd constant and folded; the first three tokens of a question are
    drawn evenly among all within 3.5 of the best score; the first token must begin with a capital
    letter and may not have opened an earlier question of the dialog. Three emulator boots gave three
    different openings; a preview with the real 30B model on the PC (tools/ref.py, same rule) gave
    "Given that a=2, b=3, and c=4, what is" and, with the first rule, a question about the cost of a
    trip to Japan.
  - Flow on the owner's wish: one dialog while the context has room for one more exchange, then a
    new chat with a new subject (was: a new chat every three exchanges).
  - Demo 3, smallest (`DEMO_MIN`, `kilomind-pi4-min`, 7,303 bytes packed): demo 2 with the whole
    model read before the chat (shared part, then all experts in one piece; map and percentage as
    progress), no on-demand or background loading, no "in RAM" bookkeeping, no orange or dark cells,
    no error texts, no `loaded` line.
  - Tests: emulator runs with the small model (self-talk; load-all from the emulated card with the
    2-layer 30B cut); both packed twins boot in QEMU's Pi 4 model. Not yet on the board in this
    form. The release program is byte-for-byte unchanged (9,972).
- 2026-11-30, owner's photo of demo 2 on the board (the build before the randomness fix): after the
  question the text went on in the question's colour with an answer ("Sure! A laptop is ..."), and
  the real answer then repeated it. Cause: the model, writing the user's turn, did not end it and
  went on to answer its own question inside that turn, up to the length limit. Now a question ends
  at its question mark at once, or at the first line end; the line-end token is not given to the
  model. The cursor block is erased before every token (a block could stay behind in the text).
  Demo 3 has the same code and the same fix. The photo also shows that demo 2 runs on the board
  without any USB code: the panel stays powered.
