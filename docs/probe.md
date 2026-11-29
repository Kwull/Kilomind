# Running the probe image

The order of all first tests on a Pi 5 is in `device-test.md`; this file has the details of the probe.

**Untested on hardware.** This is the probe for the Raspberry Pi 5. It shows a report and measures the things the Pi 5 version of 10KILOMIND depends on. It has passed the emulator tests and has never run on a real Raspberry Pi 5, so a black screen on the first try is possible. In that case see "If nothing appears". The Pi 4 build of the same probe has run on the owner's board (`probe-pi4.md`).

## What it does to the hardware

- It only reads from the SD card. There is no write command in the code.
- It writes one test word per GB of RAM.
- It asks the firmware for the top CPU clock if the CPU runs slower.
- It drives the fan pin low, then high, then low again (seconds 15 to 45).
- It runs all four cores at full load for 60 seconds, then idles.

To stop it, unplug the power.

## What you need

- Raspberry Pi 5, 16 GB or 8 GB, with the Active Cooler and the 5 A power supply.
- An SD card. Use the card you plan to use later, because the measured read speed is that card's speed. Everything on it is erased.
- HDMI monitor on the port next to the USB-C power connector (HDMI0).
- The USB keyboard, plugged into the port you would normally use. It is not used yet, but the report shows which port it is on.
- Optional: Raspberry Pi Debug Probe on the 3-pin UART connector, 115200 baud. Everything on screen also goes there.

## Steps

1. Flash `kilomind-pi5-probe-card.img.xz` to the SD card with Raspberry Pi Imager: choose "Use custom" as the operating system and select the file. Answer "No" when it asks about OS customisation.
2. Put the card in the Pi, connect monitor and keyboard, power on.
3. Watch the fan during the first minute. The last line on screen says what the program does with the fan pin:
   - seconds 0-15: `fan pin untouched`
   - seconds 15-30: `fan pin LOW`
   - seconds 30-45: `fan pin HIGH`
   - after that: `fan pin LOW`
4. After about 70 seconds take a photo of the whole screen. On a screen lower than 1,000 pixels (the 1600 x 720 panel) the probe uses its small 8 x 16 font so that the whole report fits.

## What to send back

- The photo.
- For each fan phase: was the fan running or stopped?
- The card's brand and model.
- Which board (8 or 16 GB).

## Second test: gzip

This checks whether the firmware unpacks a compressed program, which makes the file on the card almost half the size.

1. Put the card in a PC. Open `config.txt` on the drive named `KILOMIND`.
2. Put a `#` in front of `kernel=kernel_2712.img` and remove the `#` in front of `kernel=kernel_gz.img`. Save.
3. Boot the Pi again. The first line should now say `(gzip image)`.

Send back whether it booted.

## Reading the report

| Line starts with | Meaning |
|---|---|
| `kilomind probe 1 (plain image) EL2` (the probe still prints the project's first name) | Which program file booted, the CPU level it started at, where the device tree is, the CPU type (a Pi 5 shows `414fd0b1`) |
| `firmware ... board ... RAM` | Firmware version, board revision, RAM size, timer rate (54,000,000 on a Pi 5), result of the first firmware request (0 = ok) |
| `clocks:` | CPU clock now, its lowest and highest value, UART and SD controller clocks |
| `temperature` | Chip temperature and the firmware's limit |
| `screen` | Display size, bytes per pixel, bytes per line, framebuffer address, text columns x rows |
| `cpu speed measured` | Real CPU speed from a timed loop. Should be about 2400 MHz |
| `pcie` (2 lines) | 16 registers of the PCIe controller that leads to RP1. Needed to plan the USB driver |
| `RP1 id` | `20001927` and `reachable 1` mean RP1 can be used without PCIe setup code |
| `usb0`, `usb1` | The two USB controllers and the state of each port. Shows where the keyboard is |
| `fan pin:` | Fan pin registers as the firmware left them |
| `sd:` and `sd cfg:` | SD controller registers as the firmware left them (speed mode, clock) |
| `sd ok, mode 1` | The card could be read with the firmware's setup. `mode 2` means the program had to start the card itself. PIO and DMA are the two read methods, in KB/s. `checksum ok` means 16 MB arrived without a wrong bit |
| `cores 1-3 running: 1 1 1` | The other three cores started |
| `RAM check` | One test word per GB written and read back |
| `memory read MB/s` | How fast 1, 2 and 4 cores read RAM. Reply speed follows from the 4-core numbers |
| last line | Seconds, temperature, CPU clock, firmware warning flags (0 = none), memory speed, fan pin state |

`flags` other than `00000000` mean the firmware saw low voltage or throttled the CPU.

## If nothing appears

- Wait 30 seconds. Some monitors take long to wake up.
- Check that the cable is in HDMI0, the port next to the power connector.
- Look at the green LED. A repeating blink pattern is a firmware error code, which means the firmware did not start the program at all.
- If the monitor shows the Raspberry Pi diagnostics screen with text, take a photo of it.
- With a Debug Probe attached, the UART output shows how far the program got. Its first line is `kilomind probe starting`.

Send whatever you see. The next build is made from that.
