# Requirements

Last change: 2026-11-29. In the state columns "board" means the worklog records it as seen on the owner's Raspberry Pi 4, and "emulator" means it works in QEMU and has no such record.

## Purpose

A chat terminal for a local LLM on a Raspberry Pi, with no operating system. The owner powers on the Pi, types a message on a USB keyboard and reads the answer on an HDMI screen. On screen the program is called 10KILOMIND.

Two goals drive every choice: the program file on the card must be as small as possible (measured in bytes), and replies must be as fast as the board allows. Since 2026-11-28 the owner counts only the file on the card: how much RAM the program uses does not count, as long as the model's speed is not touched.

## Target

The target is the owner's machine (decision 54). The Raspberry Pi 5 was the first target; its version still builds from the same sources and is untested on hardware.

| Part | Requirement |
|---|---|
| Board | Raspberry Pi 4 Model B with 8 GB (revision d03115) |
| Storage | SD card, 8 GB or larger, that supports 1.8 V signals and the DDR50 mode. The release has no fallback for other cards |
| Screen | Waveshare 10.4HP-CAPQLED, 1600 x 720, on HDMI0, in an old Toshiba laptop case. The bezel hides the edges: 28 pixels at the left, 64 at the right and 24 at the top and bottom stay unused |
| Input | The laptop's keyboard on a Teensy 4.1 (a high-speed USB device with a boot-protocol keyboard interface), on a USB 2 port |
| Power | Official supply. The panel is powered through its USB touch cable from the Pi |

Pi 5 version: Raspberry Pi 5 with 16 GB, a card of 16 GB or larger, any HDMI monitor, a wired USB keyboard, the Active Cooler, optionally a Debug Probe on the UART connector.

## Functional requirements

| Id | Requirement | State |
|---|---|---|
| F1 | Boot from the SD card with no operating system | board |
| F2 | One SD card image holds the program and the model; flashing that one file is the whole installation | board (`build/kilomind-pi4-card.img`) |
| F3 | Text screen on HDMI, 8x16 font, drawn double size from 1,600 pixels of screen width (on the owner's panel 94 columns inside the margins, 62 of them for text) | board |
| F4 | Load the model from the SD card | board. The Pi 4 release loads without checksums (decision 66); the Pi 5 version verifies them |
| F5 | Show load progress while the model loads | board: the expert map fills with colour and the percentage stands at the top right |
| F6 | USB keyboard: typing, Backspace, key repeat, Enter, US layout | board, behind the hub inside the Pi 4's USB chip |
| F7 | Chat: the user's message goes to the model, the reply appears token by token | board |
| F8 | The chat history stays in the model's context between turns; old turns drop out when it is full | emulator: when the context (2,048 tokens) is full the older half of the conversation is forgotten and the chat goes on; an answer longer than half the context ends |
| F9 | A "new chat" key clears the history without reloading the model | emulator: Esc |
| F10 | The message is processed while it is typed, so the reply starts right after Enter | emulator; part of the build that runs on the board, no separate report from there |
| F11 | Number of active experts (6 or 8) can be changed | at build or convert time, not at runtime. The owner stays at 8 |
| F12 | Errors are shown as short codes with a number | Pi 4 release: `E03 n` and `E05 n`. Pi 5 version: E01 to E05 with text, on screen and UART |
| F13 | Any key stops a running answer | emulator; part of the build that runs on the board, no separate report from there |
| F14 | Tokens per second are shown in large digits while an answer is written, and in the line after each answer | board |
| F15 | A map at the right shows which experts each layer uses, whether an expert is on the card or in RAM, and whether it was just read from the card | board |
| F16 | The program shows the size of its own file in bytes | board: bottom left, with the board and its RAM. The boot self-display that showed the file's bytes was removed (decision 62) |
| F17 | A model that does not fit the board's RAM is refused with a message | Pi 5 version only (E04, emulator). The Pi 4 release has no such check: its card holds the model that fits |
| F18 | The first prompt needs no computing: the state after the system prompt is stored in the model file | board |

## Constraints

| Id | Constraint | Source |
|---|---|---|
| C1 | No operating system on the Pi | owner |
| C2 | The Pi program is not written in C. It is AArch64 assembly (GNU assembler). PC-side tools are Python; the packer is C (it runs on the PC only) | owner |
| C3 | USB keyboard and HDMI monitor. No PS/2, no helper microcontrollers | owner |
| C4 | No network and no online model | owner |
| C5 | English only: ASCII font, US keyboard layout, model output limited to ASCII tokens | owner |
| C6 | The font is part of the program | owner |
| C7 | The model lives on the SD card, in the same image as the program (changed from USB NVMe on 2026-11-27) | owner |
| C8 | The program never writes to the SD card | design |
| C9 | Polling only, no interrupts | design |
| C10 | Devices are plugged in before power-on. No hot-plug, no external USB hubs (the hub inside the Pi 4's USB chip is handled) | design |
| C11 | The screen is the firmware's framebuffer. No GPU driver | design |
| C12 | Model weights keep llama.cpp's quantization formats bit for bit. The converter reorders and trims, it does not quantize | design |
| C13 | Whatever the firmware can do for free is left to the firmware (config.txt options, the screen, loading the program file). Unpacking is the exception: the program's own packer is smaller than the firmware's gzip | design |
| C14 | The font stays 8x16 | owner. An 8x8 font was measured on 2026-11-29: 55 to 59 bytes smaller, not adopted |

## Non-functional requirements

### Size

| Id | Requirement |
|---|---|
| N1 | The packed program file on the card is below 10,000 bytes. Met: 9,972 bytes (`kernel_pk.img`, the program and its own unpacker) with every feature in the table above. Smaller is better |
| N1a | The owner's dream is about 8,000 bytes. Open. The one measured way there is to give up the USB keyboard: with the keyboard on the serial line (`kilomind-pi4-ser`, no USB, PCIe or hub code) the packed file is 8,311 bytes. The owner has not chosen it |
| N2 | The program in memory has no limit of its own (owner, 2026-11-28). Now: 20,960 bytes of code, text and font, and 236 KB of zeroed working memory |
| N3 | No table or data in the program that can live in the model file instead, except the font and the colour tables |

History of the packed size on the Pi 4: 11,380 bytes with everything; 11,161 without demo typing and debug serial output; 10,430 with the card start for the owner's board only and no checksums (this build ran on the board); 9,972 after the start-up checks and reports went and Esc and trimming came in. A build padded to exactly 10,000 bytes existed for a day (decision 67); the owner then said that below 10,000 is as good and smaller is better.

The Pi 5 version is 10,607 bytes packed and 21,572 plain. It keeps the card-start fallbacks, PIO reads, checksums, the debug UART, the exception report and the start-up checks.

### Speed

| Id | Requirement |
|---|---|
| N4 | Pi 4, the 30B model with 80 of 128 experts per layer: as fast as the memory bus allows. Measured: 2.7 tokens per second with all experts in memory. The model needs 1,098 MiB of weights per token and the board reads 3.5 GB/s with four cores, which allows about 3.2. The CPU is not the limit: 1,500 MHz and 1,800 MHz give the same rate |
| N5 | Pi 5 with 16 GB, the full model: at least 8 tokens per second. Not measured. At an assumed 10 GB/s the limit is 8.7 |
| N6 | The reply starts soon after Enter for a message typed at normal speed. With typing-ahead only the last word and 5 fixed tokens are left after Enter: about 2.5 s at 2.7 tokens per second (computed, not timed on the board) |
| N7 | Speed does not fall by more than 20% as the chat grows. With the 8-bit key/value cache, 1,000 tokens of context add 49 MB to the 1,098 MiB read per token (4%); the full 2,048 tokens add 9% (computed) |
| N8 | The chat is usable soon after power-on. Measured on the Pi 4: the shared part of the model (573 MiB) is read in 13.0 s at 43 MB/s, then the prompt appears. Experts are read when first needed and in the background; reading all 5.6 GiB takes about 2 minutes 20 seconds at that speed (computed). The board's EEPROM has a boot order that tries USB first, which adds about 25 s before the card is read; that is a setting on the board |

### Reliability

| Id | Requirement | State |
|---|---|---|
| N9 | A device that does not answer gives an error code or a stop, not wrong output | The Pi 4 release reports a failed load as `E03 n` or `E05 n` and stops. `run_job` waits without a time limit for a core that has started |
| N10 | A CPU fault shows the fault registers | Pi 5 version only. The Pi 4 release halts without a message (cut for size) |
| N11 | Every part of the model is checked with CRC-32 before it is used | Pi 5 version only. The Pi 4 release does not check (decision 66); a read error that the SD controller reports still stops the load with `E03` or `E05` |
| N12 | The same start sequence every time: fixed ports, no device scanning beyond what is needed | met |
| N13 | Full CPU load without thermal trouble | Pi 4: 46 C after 26 s with one core busy (probe); no long-run measurement. Pi 5: the program drives the fan pin, untested |
| N14 | The program cannot damage the card or the board: no SD write commands exist in the code, and only documented registers are written | met |

### Testability and build

| Id | Requirement |
|---|---|
| N15 | Everything that does not depend on the board is tested in the emulator before it goes to a real board (`make test`, `make test-engine`, `make test-experts`). What the emulator cannot run (the lean card start, PCIe and the VL805) is first tested on the board |
| N16 | The inference engine's output is compared with a reference on the PC that reads the same GGUF file (`tools/ref.py`): number by number on short cases, token by token on full runs. Both kernel sets (with and without dot product) are compared |
| N17 | The build needs no root access and no manual tool installation beyond `tools/get-tools.sh` |
| N18 | Each routine states its inputs, outputs and the registers it changes |

## Out of scope

Network, Wi-Fi, Bluetooth, sound, GPU, languages other than English, saving chats, switching models at runtime, external USB hubs, hot-plug, boards other than the Raspberry Pi 4 and 5.

## Open questions

1. Does the 9,972-byte build behave on the board as in the emulator (Esc, trimming at a full context, the trimmed start-up code)?
2. Do the prefetch hints in the 2-bit and 3-bit kernels change the 2.7 tokens per second?
3. How long does the packed program take to unpack itself on the board? It runs there; the time was not measured.
4. Does the owner want the serial keyboard variant for the 8,000-byte goal?
5. Everything about the Pi 5 version on a real board (`device-test.md`).
