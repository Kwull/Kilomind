# Roadmap

Last change: 2026-11-29.

## Where things stand

10KILOMIND runs on the owner's Raspberry Pi 4 (8 GB) with his keyboard and screen. That version is the release. The Pi 5 version builds from the same sources and has only run in the emulator; work on it is on hold (owner's decision, 2026-11-28).

| Part | State |
|---|---|
| Probe for the Pi 4 | Ran on the board (four images, the last two with a report); its work is done. Results in `hardware-notes.md` |
| Converter, reference, batch statistics tool | Work. The 30B converts in about 12 minutes including the start state |
| Inference engine: 2-, 3-, 4-, 8-bit kernels with and without dot product, experts, 8-bit key/value cache | Compared with the reference in the emulator (Cortex-A76 and Cortex-A72 builds). On the board: 2.7 tokens per second |
| Tokenizer | Works. 440 test strings, no differences from Python |
| Chat loop with typing-ahead, console, header with model line, footer, expert map, load progress on the map | On the board |
| Esc for a new chat; forgetting the older half of the conversation when the context is full | Emulator-tested (2026-11-29). Not yet run on the board |
| Model loading from the SD card: staged, most used experts first | On the board: 43 MB/s in DDR50 at 1.8 V, shared part in 13.0 s. The release loads without checksums |
| USB keyboard (xHCI, boot protocol, key repeat, US layout, one hub) | On the board, behind the VL805's hub, with the owner's Teensy 4.1 keyboard |
| Packer and unpacker | On the board with the 10,430-byte build. Unpack time not measured |
| Pi 4 card image | `build/kilomind-pi4-card.img`, 6.8 GiB, with the 9,972-byte program |
| Pi 5 version | Builds (21,572 bytes plain, 10,607 packed), passes the emulator tests, image `build/kilomind-pi5-card.img` (9.83 GiB). Untested on hardware |

## Open, in the order I would do them

1. Run the 9,972-byte build on the board. To check: it boots with the trimmed start-up code, Esc gives a new chat, a long chat goes on past the full context, and whether the prefetch hints change the 2.7 tokens per second.
2. The owner's choice for the 8,000-byte dream. The measured option is the serial keyboard variant (`kilomind-pi4-ser`, 8,311 bytes packed), which gives up the USB keyboard.
3. Sampling other than "best token" (temperature, top-k), if the owner wants it. It costs bytes.
4. The Pi 5 version on a real board, if one is at hand: `device-test.md`.

## Decided, not open any more

| Topic | Decision |
|---|---|
| Card speed | DDR50 at 1.8 V, 43 MB/s. SDR104 was tried: the controller's tuning does not finish on the Pi 4 |
| Experts per token | 8. The 6-expert kernel was built and dropped by the owner |
| Overclock | None. `arm_boost=1` (1,800 MHz) is on; the rate is the same as at 1,500 MHz |
| Font | 8x16 stays. The 8x8 option saves 55 to 59 bytes |
| Exact 10,000 bytes | Dropped. Below 10,000 is as good, smaller is better |
| Boot self-display, demo typing on the Pi 4, `usb:` debug lines | Removed |

## Known gaps and limits

- The release is built for one machine. Its card start has no fallback: a card that does not do 1.8 V and DDR50 gives `E03 1`. It has no checksums on loaded data, no exception report (a CPU fault halts without a message), no check that the model fits the RAM, and no debug UART.
- The lean card start, the PCIe bring-up and the VL805 cannot run in any emulator. Changes to them are first tested on the board.
- Without `bcm2711-rpi-4-b.dtb` on the card the Pi 4 firmware does not start the program (owner's report; he had removed several files at once, so the cause is assumed).
- The board's EEPROM boot order tries USB before the card, which adds about 25 seconds at power-on.
- The keyboard must be plugged in at power-on. One hub level is handled (the one inside the VL805); external hubs are not.
- Answers are chosen greedily (always the best token). Good for tests because it is repeatable.
- The context is 2,048 tokens. When it is full the older half of the conversation is forgotten; an answer longer than half the context ends.
- The 80-expert model costs 13% perplexity against the full model (measured on the PC). The full model needs the 16 GB Pi 5.
- `run_job` waits without a time limit for a core that has started.
- Cards under 4 GB (byte addressing) are not supported.
- Pi 5 version: nothing specific to that board has run on hardware. The USB driver there depends on three unconfirmed things: RP1 reachable through `pciex4_reset=0`, RP1 seeing RAM at physical address + 0x10_0000_0000, and the behaviour of RP1's controller. Its card start has no fast mode (50 MHz at most) unless the firmware's own card setup can be reused.
- No licence chosen for the project's own code. Nothing committed to git.
