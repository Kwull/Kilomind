# Hardware notes

Facts the code relies on, where each comes from, and how far it is verified. Nothing here has been confirmed on a real Raspberry Pi 5 by this project yet; the probe image does that.

Sources:
- Circle: https://github.com/rsta2/circle, commit 20bc310 (2026-11-21). A bare-metal library that is tested on the Pi 5.
- Linux DT: `bcm2712.dtsi`, `bcm2712-rpi-5-b.dts`, `rp1.dtsi` from raspberrypi/linux, branch rpi-6.12.y.
- Linux drivers: `pcie-brcmstb.c`, `sdhci-brcmstb.c`, `mfd/rp1.c`, same branch.
- Raspberry Pi documentation: `config_txt/boot.adoc` and `overclocking.adoc` in raspberrypi/documentation.

## Addresses

| What | Address | Source |
|---|---|---|
| Program load address | 0x80000 with `kernel_address=0x80000` (0x200000 without it) | Circle `config64.txt` and its history |
| Firmware (ARM Trusted Firmware) | 0x0 - 0x7FFFF | Circle `memorymap.txt` |
| SoC peripherals | 0x10_7C00_0000 | Circle `bcm2835.h` |
| Firmware mailbox | 0x10_7C01_3880 | Circle, Linux DT |
| Debug UART (PL011, 3-pin connector) | 0x10_7D00_1000 | Circle `serial.cpp`, Linux DT `uart10` |
| SD card controller (SDHCI) | 0x10_00FF_F000, config block at 0x10_00FF_F400 | Circle `bcm2835.h`, Linux DT `sdio1` |
| PCIe root complex for RP1 | 0x10_0012_0000 | Linux DT `pcie2` |
| RP1 registers | 0x1F_0000_0000 | Circle `bcm2712.h`, Linux DT |
| RP1 chip id | RP1 base + 0, expected 0x20001927 | Linux `rp1.c` |
| USB controllers (xHCI, Synopsys DWC3) | 0x1F_0020_0000 and 0x1F_0030_0000 | Circle `bcm2711.h`, Linux `rp1.dtsi` |
| RP1 GPIO bank 2 (pins 34-53) | IO 0x1F_000D_8000, RIO 0x1F_000E_8000, pads 0x1F_000F_8000 | Circle `gpiopin2712.cpp` |

## Behaviour

| Fact | Source | Verified here |
|---|---|---|
| The firmware starts the program at EL2, MMU off, device tree pointer in x0 | Circle start-up code | emulator only |
| Cores 1-3 are started with PSCI `CPU_ON` (SMC, function 0xC4000003, target = core << 8) | Circle `multicore.cpp`, Linux DT (`enable-method = "psci"`) | no |
| The core number is in MPIDR bits 8-15 on the Cortex-A76 | Circle | no |
| Mailbox: write at +0x20, read at +0x00, status at +0x18 (bit 30 empty) and +0x38 (bit 31 full), channel 8, buffer address ORed with 0xC0000000 | Circle `bcmmailbox.cpp`, `bcmpropertytags.cpp` | emulator |
| Framebuffer: tags set physical size, set virtual size, set depth, set virtual offset, allocate, get pitch; returned address ANDed with 0x3FFFFFFF | Circle `bcmframebuffer.cpp` | emulator |
| The Pi 5 firmware gives a 16-bit framebuffer unless `config.txt` has `framebuffer_depth=32` and `framebuffer_ignore_alpha=1` | Circle commit 0f998dc5 | no |
| The debug UART clock rate comes from the firmware (clock id 2). Linux's device tree says 9.216 MHz, Circle's fallback is 44 MHz | Circle, Linux DT | no |
| The Pi 5 needs `bcm2712-rpi-5-b.dtb` and `overlays/bcm2712d0.dtbo` next to the program | Circle `boot/README` | no |
| `os_check=0` switches off the firmware's check for a compatible OS (documented for bare metal) | Raspberry Pi documentation | no |
| `pciex4_reset=0` keeps the PCIe link to RP1 configured for the program | Raspberry Pi documentation | no |
| A program file may be gzip-compressed; the firmware recognises it by its first bytes | Raspberry Pi documentation (written for kernels) | no |
| The fan is on RP1 GPIO45, driven low to run (PWM polarity inverted in the device tree) | Circle `cputhrottle.cpp`, Linux DT `cooling_fan` | no |
| RP1 GPIO: function 5 is plain GPIO; register views +0x2000 set bits, +0x3000 clear bits | Circle `gpiopin2712.cpp` | no |
| SD controller base clock 200 MHz; the slot supports UHS-I up to SDR104; I/O voltage is switched by a GPIO regulator | Circle, Linux DT | no |
| RAM is one block from address 0. Board revision bits 20-22 give the size (5 = 8 GB, 6 = 16 GB) | Raspberry Pi revision codes, Circle | no |
| SDRAM overclocking is not supported on the Pi 4 and later | Raspberry Pi documentation | - |
| RP1 (and so its USB controllers) sees RAM at physical address + 0x10_0000_0000 | Linux DT `dma-ranges` of `pcie2`; this is what Linux programs, the firmware's own setting is unknown until the probe's `pcie` lines are read | no |
| RP1's USB controllers are xHCI version 1.1 with 64-byte contexts | Circle `xhciconfig.h` | no |

## Emulator facts

| Fact | Consequence |
|---|---|
| QEMU has no Raspberry Pi 5 machine | The emulator build uses Pi 4 addresses (`--defsym QEMU=1`) |
| QEMU's raspi4b attaches the SD card to the controller at 0xFE30_0000, not the one at 0xFE34_0000 | Emulator build uses 0xFE30_0000 |
| That controller reports no DMA support | The DMA path is tested on the `virt` machine with `sdhci-pci` |
| An SD image under 2 GB is emulated as an old card with byte addressing | Test images are padded to 4 GB |
| QEMU starts cores from the Pi 3/4 spin table at 0xD8, not with PSCI | The emulator build uses the spin table; the PSCI path is untested |

## Raspberry Pi 4 Model B 8 GB: measured on the owner's board, 2026-11-28

First facts in this project that come from real hardware (probe photo; board revision d03115, bootloader 2026/01/09, firmware 68a5ffa7).

| Fact | Value |
|---|---|
| Start | The program is entered at EL2; the firmware's mailbox answers; timer 54 MHz |
| CPU | Cortex-A72 (id 410fd083), 1,500 MHz. `ID_AA64ISAR0` = 0x10000: CRC32 instructions yes; dot product, AES, SHA no |
| RAM | 8 GB reported and reachable (test words in GB 1 to 7 read back) |
| Screen | The firmware shows nothing on the Waveshare 10.4HP-CAPQLED unless `config.txt` sets the mode (`hdmi_group=2`, `hdmi_mode=87`, `hdmi_timings=1600 0 80 32 112 720 0 30 3 33 0 0 0 60 0 87000000 0`). With it: 1600 x 720, 16 bits per pixel, pitch 3200, framebuffer at 0x3e9c8000. The bezel of the owner's case hides about 12 pixels at the left and 8 at the top |
| SD card | A read with the controller as the firmware leaves it fails. After the program's own card start (25 MHz, 4 data lines): 11.8 MB/s with PIO and with DMA, 16 MB checksum correct. DMA works with bus address = physical address |
| Other cores | Start through the spin table (0xd8 + 8 x core) when the entry address is written through the uncached view. With a cached write they did not start (first run); confirmed fixed on the second run: `cores 1-3 running: 1 1 1` |
| Memory read speed | 1 core 3,954 MB/s, 2 cores 3,813, 4 cores 3,542 (second run, all cores running). More cores do not read more: the memory bus is the limit, about 3.5 to 3.9 GB/s in all |
| Screen margins | With 28 pixels left and right and 24 top and bottom, the frame the probe draws is visible on all four sides in the owner's case |
| PCIe to the USB chip (VL805) | Held in reset when the program starts: status 0, reset register 3. USB needs the program's own PCIe bring-up, and on this board revision a firmware call that loads the VL805's firmware |
| Boot order | The board's EEPROM has BOOT_ORDER 0xf14: USB first, then SD. That adds about 25 seconds before the card is tried. It is a setting in the EEPROM, not on the card |
| Temperature | 35 C idle, 46 C after 26 s with one core busy |
| 10KILOMIND itself (first run, then named KILOMIND) | Boots and answers with the 30B model (80 experts per layer). Shared part of the model: 573 MiB in 25.9 s, 22 MB/s: the 50 MHz card mode works |
| PCIe and USB chip | With the program's bring-up the link comes up (status 0xb0), the VL805 is found (id 34831106) and its xHCI registers answer (0x01000020: 32 bytes of capability registers, version 1.00). The keyboard behind it works since two fixes: the controller asks for 31 scratch pages (the driver allowed 8), and its 64-bit registers have to be written as two 32-bit halves, because the PCIe bridge does not pass 64-bit accesses |
| SD card, 1.8 V modes | The switch to 1.8 V works (card power cycled through the firmware's port expander pin 6, signals switched with pin 4). DDR50: 40 MB/s, shared part of the model in 13.9 s. SDR104: the controller's tuning does not finish within 40 blocks. Base clock of the SD controller: 100 MHz |
| Screen position | The visible area needs 64 pixels of margin at the right, 28 at the left, 24 top and bottom |
| CPU clock and speed | With `arm_boost=1` the firmware reports 1800 MHz. Tokens per second stay at 2.7, the same as at 1500 MHz: memory is the limit. Card with the cached loader: 43 MB/s |
| Prefetch hints | `prfm` 10 cache lines ahead in the 2-bit and 3-bit kernels: no change, 2.7 t/s with and without |
| Speed | 2.7 tokens per second with the 80-expert 30B model once all experts are in memory (owner's reading of the header) |
| Keyboard | Teensy 4.1 with Frank Adams' laptop keyboard controller firmware on the Toshiba's own keyboard: a high-speed composite USB device with a boot-protocol keyboard interface |
| Panel power over USB | The panel is powered through its USB touch cable from the Pi. Its touch controller must be given a USB configuration, or the panel goes dark (an addressed but unconfigured device may draw little current). The driver now configures every device it finds |

