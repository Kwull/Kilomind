# Build with the tools fetched by tools/get-tools.sh into .tools/
T       := $(CURDIR)/.tools/root
export LD_LIBRARY_PATH := $(shell find $(T)/usr/lib $(T)/lib -type d 2>/dev/null | tr '\n' ':')
AS      := $(T)/usr/bin/aarch64-linux-gnu-as
LD      := $(T)/usr/bin/aarch64-linux-gnu-ld
OBJCOPY := $(T)/usr/bin/aarch64-linux-gnu-objcopy
OBJDUMP := $(T)/usr/bin/aarch64-linux-gnu-objdump
NM      := $(T)/usr/bin/aarch64-linux-gnu-nm

SRC := $(wildcard src/*.S src/*.inc)
B   := build
# Assembler flags of the Raspberry Pi 4 builds. Set here, at the top, because the build rules below
# use them at the moment they are read.
PI4FLAGS := --defsym PI4=1 --defsym NODOT=1 --defsym NOUART=1

all: $(B)/probe.img $(B)/probe-gz.img $(B)/probe-qemu.img

src/font.inc: third_party/spleen/spleen-8x16.bdf tools/mkfont.py
	python3 tools/mkfont.py $< $@

# $(1) = output name, $(2) = extra assembler flags
define BUILD
$(B)/$(1).elf: $(SRC) src/font.inc
	@mkdir -p $(B)
	$(AS) -I src $(2) -o $(B)/$(1).o src/probe.S
	$(LD) -Ttext=0x80000 -e _start -o $$@ $(B)/$(1).o
$(B)/$(1).bin: $(B)/$(1).elf
	$(OBJCOPY) -O binary $$< $$@
endef
$(eval $(call BUILD,probe,))
$(eval $(call BUILD,probe-gzv,--defsym GZ=1))
$(eval $(call BUILD,probe-qemu,--defsym QEMU=1))
# the probe for a real Raspberry Pi 4
$(eval $(call BUILD,probe-pi4,--defsym PI4=1))
$(B)/probe-pi4.img: $(B)/probe-pi4.bin
	python3 tools/trim.py $< $@
image-pi4: $(B)/kilomind-pi4-probe-card.img.xz
$(B)/kilomind-pi4-probe-card.img: $(B)/probe-pi4.img tools/mkimage.py boot/config-pi4.txt
	python3 tools/mkimage.py --board pi4 --out $@ --kernel $(B)/probe-pi4.img --test-mib 16
$(B)/kilomind-pi4-probe-card.img.xz: $(B)/kilomind-pi4-probe-card.img
	xz -T0 -6 -k -f $<
$(eval $(call BUILD,probe-qemu-tests,--defsym QEMU=1 --defsym TESTS=1 --defsym FORCE_W=1920 --defsym FORCE_H=1080 --defsym FB_DEPTH=32))

# kernel files: trailing zero padding removed (the loader does not need it)
$(B)/probe.img: $(B)/probe.bin
	python3 tools/trim.py $< $@
$(B)/probe-qemu.img: $(B)/probe-qemu.bin
	python3 tools/trim.py $< $@
$(B)/probe-gz.img: $(B)/probe-gzv.bin
	python3 tools/trim.py $< $(B)/probe-gzv.trim
	gzip -9 -n -c $(B)/probe-gzv.trim > $@

$(B)/sdtest.img: test/sdtest.S $(SRC)
	@mkdir -p $(B)
	$(AS) -I src --defsym VIRT=1 -o $(B)/sdtest.o test/sdtest.S
	$(LD) -Ttext=0x80000 -e _start -o $(B)/sdtest.elf $(B)/sdtest.o
	$(OBJCOPY) -O binary $(B)/sdtest.elf $(B)/sdtest.bin
	python3 tools/trim.py $(B)/sdtest.bin $@

$(B)/engtest.img: test/engtest.S $(SRC)
	@mkdir -p $(B)
	$(AS) -I src --defsym VIRT=1 --defsym PRELOADED=1 -o $(B)/engtest.o test/engtest.S
	$(LD) -Ttext=0x80000 -e _start -o $(B)/engtest.elf $(B)/engtest.o
	$(OBJCOPY) -O binary $(B)/engtest.elf $(B)/engtest.bin
	python3 tools/trim.py $(B)/engtest.bin $@

# the same without the dot-product instruction, for the Cortex-A72 (Raspberry Pi 4)
$(B)/engtest-a72.img: test/engtest.S $(SRC)
	@mkdir -p $(B)
	$(AS) -I src --defsym VIRT=1 --defsym PRELOADED=1 --defsym NODOT=1 -o $(B)/engtest-a72.o test/engtest.S
	$(LD) -Ttext=0x80000 -e _start -o $(B)/engtest-a72.elf $(B)/engtest-a72.o
	$(OBJCOPY) -O binary $(B)/engtest-a72.elf $(B)/engtest-a72.bin
	python3 tools/trim.py $(B)/engtest-a72.bin $@

# The terminal. $(1) = output name, $(2) = assembler flags.
# The terminal is built from a copy of the sources that tools/units.py cuts into
# movable units; src/order.txt gives their order (found by tools/order.py).
$(B)/u/kilomind.S: $(SRC) tools/units.py
	@mkdir -p $(B)
	python3 tools/units.py split src $(B)/u
$(B)/u/kilomind.ld: src/order.txt tools/units.py
	@mkdir -p $(B)/u
	python3 tools/units.py ld src/order.txt $@
# A build can have its own order of units: ORDER_<name> := file (set before the TERM line).
define TERM
$(B)/u/$(1).ld: $(if $(ORDER_$(1)),$(ORDER_$(1)),src/order.txt) tools/units.py
	@mkdir -p $(B)/u
	python3 tools/units.py ld $$< $$@
$(B)/$(1).img: $(B)/u/kilomind.S $(B)/u/$(1).ld
	$(AS) -I $(B)/u $(2) -o $(B)/$(1).o $(B)/u/kilomind.S
	$(LD) -T $(B)/u/$(1).ld -e _start -o $(B)/$(1).elf $(B)/$(1).o
	$(OBJCOPY) -O binary $(B)/$(1).elf $(B)/$(1).bin
	python3 tools/trim.py $(B)/$(1).bin $$@
endef
# A packed program: the unpacker (src/uncm.S) with the packed image behind it.
# $(1) = name of the unpacked build.
$(B)/cmpack: tools/cmpack.c
	@mkdir -p $(B)
	gcc -O2 -w -o $@ $< -lm
define PACKED
$(B)/$(1)-packed.img: $(B)/$(1).img src/uncm.S tools/cmpack.c tools/pack.py $(B)/cmpack
	@mkdir -p $(B)/pk-$(1)
	python3 tools/pack.py --filter $(B)/$(1).img $(B)/pk-$(1)/filtered.bin $(B)/pk-$(1)/packed.inc
	n=`stat -c %s $(B)/pk-$(1)/filtered.bin`; $(B)/cmpack $(B)/pk-$(1)/filtered.bin $(B)/pk-$(1)/packed.bin $$$$n $$$$n
	$(AS) -I $(B)/pk-$(1) $$(PADFLAG_$(1)) -o $(B)/pk-$(1)/unpack.o src/uncm.S
	$(LD) -Ttext=0x80000 -e _start -o $(B)/pk-$(1)/unpack.elf $(B)/pk-$(1)/unpack.o
	$(OBJCOPY) -O binary $(B)/pk-$(1)/unpack.elf $$@
	python3 tools/padto.py $$@ "$(PADTO_$(1))" "$$(PADFLAG_$(1))"
	@ls -l $$@ | awk '{print "$$@: " $$$$5 " bytes"}'
endef
$(eval $(call PACKED,kilomind-pi5))
$(eval $(call PACKED,kilomind-pi5-release))
$(eval $(call PACKED,kilomind-virt))
$(eval $(call PACKED,kilomind-virt-sd))
$(eval $(call PACKED,kilomind-virt-big))
# emulator, model already in RAM at 0x50000000
$(eval $(call TERM,kilomind-virt,--defsym VIRT=1 --defsym PRELOADED=1))
# emulator run where the SD image file is the emulated RAM: the model then sits
# at RAM start + its position in the image (0x12000000)
$(eval $(call TERM,kilomind-virt-big,--defsym VIRT=1 --defsym PRELOADED=1 --defsym MODEL_BASE=0x52000000 --defsym VIRT_RAM_GB=12))
# Demo for photos and video on the owner's machine (docs/demo.md): no keyboard needed, the program
# types a script by itself; the bottom line shows the size of the release program.
$(eval $(call TERM,kilomind-pi4-demo,$(PI4FLAGS) --defsym DEMO_KEYS=1 --defsym DEMO_BYTES=9972))
$(eval $(call PACKED,kilomind-pi4-demo))
# Demo 2 (docs/demo.md): the model talks with itself; no script, no keyboard, no USB code
ORDER_kilomind-pi4-selftalk := src/order-selftalk.txt
$(eval $(call TERM,kilomind-pi4-selftalk,$(PI4FLAGS) --defsym DEMO_SELF=1))
$(eval $(call PACKED,kilomind-pi4-selftalk))
$(eval $(call TERM,kilomind-pi4emu-selftalk,$(PI4FLAGS) --defsym PI4EMU=1 --defsym FORCE_W=1600 --defsym FORCE_H=720 --defsym DEMO_SELF=1))
$(eval $(call PACKED,kilomind-pi4emu-selftalk))
$(eval $(call TERM,kilomind-virt-selftalk,--defsym VIRT=1 --defsym PRELOADED=1 --defsym SCREEN_W=1600 --defsym SCREEN_H=720 --defsym DEMO_SELF=1))
# Demo 3: the smallest build. Self-talk as demo 2; the whole model is read before the chat starts,
# no fetching of experts later, no history trimming, no error texts.
ORDER_kilomind-pi4-min := src/order-min.txt
$(eval $(call TERM,kilomind-pi4-min,$(PI4FLAGS) --defsym DEMO_MIN=1))
$(eval $(call PACKED,kilomind-pi4-min))
$(eval $(call TERM,kilomind-pi4emu-min,$(PI4FLAGS) --defsym LEAN=1 --defsym PI4EMU=1 --defsym FORCE_W=1600 --defsym FORCE_H=720 --defsym DEMO_MIN=1))
$(eval $(call PACKED,kilomind-pi4emu-min))
$(eval $(call TERM,kilomind-virt-sd-min,--defsym VIRT=1 --defsym LEAN=1 --defsym SCREEN_W=1600 --defsym SCREEN_H=720 --defsym DEMO_MIN=1))
# the demo for QEMU's Pi 4 model (its SD controller, forced screen size)
$(eval $(call TERM,kilomind-pi4emu-demo,$(PI4FLAGS) --defsym PI4EMU=1 --defsym FORCE_W=1600 --defsym FORCE_H=720 --defsym DEMO_KEYS=1 --defsym DEMO_BYTES=9972))
$(eval $(call PACKED,kilomind-pi4emu-demo))
# the demo in the emulator: model from the emulated card, panel size, serial port kept
$(eval $(call TERM,kilomind-virt-sd-demo,--defsym VIRT=1 --defsym SCREEN_W=1600 --defsym SCREEN_H=720 --defsym DEMO_KEYS=1 --defsym DEMO_BYTES=9972))
# keyboard on the serial line (GPIO15) in place of USB: no USB, PCIe or hub code
$(eval $(call TERM,kilomind-pi4-ser,--defsym PI4=1 --defsym NODOT=1 --defsym SERKBD=1))
$(eval $(call PACKED,kilomind-pi4-ser))
# the Pi 4 card image as emulated RAM (8 GiB), at the size of the owner's panel: for screenshots with the real model
$(eval $(call TERM,kilomind-virt-big-panel,--defsym VIRT=1 --defsym PRELOADED=1 --defsym MODEL_BASE=0x52000000 --defsym VIRT_RAM_GB=8 --defsym SCREEN_W=1600 --defsym SCREEN_H=720))
# the same with 6 experts per token instead of the model's 8
$(eval $(call TERM,kilomind-virt-big6,--defsym VIRT=1 --defsym PRELOADED=1 --defsym MODEL_BASE=0x52000000 --defsym VIRT_RAM_GB=12 --defsym FORCE_EXPERTS=6))
# emulator, with a mark on the serial port for every piece of the line fed while typing
$(eval $(call TERM,kilomind-virt-trace,--defsym VIRT=1 --defsym PRELOADED=1 --defsym TRACE_PREFILL=1))
# emulator with the screen size of the owner's panel (Waveshare 10.4HP-CAPQLED, 1600 x 720)
$(eval $(call TERM,kilomind-virt-panel,--defsym VIRT=1 --defsym PRELOADED=1 --defsym SCREEN_W=1600 --defsym SCREEN_H=720))
$(eval $(call PACKED,kilomind-virt-panel))
# emulator, model read from the emulated SD card
$(eval $(call TERM,kilomind-virt-sd,--defsym VIRT=1))
# the same with the screen size of the owner's panel
$(eval $(call TERM,kilomind-virt-sd-panel,--defsym VIRT=1 --defsym SCREEN_W=1600 --defsym SCREEN_H=720))
# emulator test of the 1.8 V card modes: the card is asked for them whatever it says about itself
$(eval $(call TERM,kilomind-virt-sd-uhs,--defsym VIRT=1 --defsym SD_UHS=1 --defsym SD_UHS_FORCE=1))
# emulator, model from the card without checksums (as the Pi 4 build loads)
$(eval $(call TERM,kilomind-virt-sd-nocrc,--defsym VIRT=1 --defsym NOCRC=1))
# Raspberry Pi 5
$(eval $(call TERM,kilomind-pi5,))
# Raspberry Pi 4 (Cortex-A72: no dot-product instructions; no debug UART). The release build.
$(eval $(call TERM,kilomind-pi4,$(PI4FLAGS)))
# A fixed size for the packed Pi 4 program can be asked for here (PADTO_kilomind-pi4 := 10000 and the
# filler count tools/padto.py then names in PADFLAG_kilomind-pi4). Not used: smaller is better.
PADTO_kilomind-pi4 :=
PADFLAG_kilomind-pi4 :=
$(eval $(call PACKED,kilomind-pi4))
# the same with 6 experts per token in place of the model's 8: about 13% fewer bytes per token
$(eval $(call TERM,kilomind-pi4-6,$(PI4FLAGS) --defsym FORCE_EXPERTS=6))
# the same for QEMU's Pi 4 model: its SD card is on the other controller, the screen size is forced
$(eval $(call TERM,kilomind-pi4emu,$(PI4FLAGS) --defsym PI4EMU=1 --defsym FORCE_W=1600 --defsym FORCE_H=720))
$(eval $(call PACKED,kilomind-pi4emu))
# the same with the trimmed start-up code of the real board (LEAN), keeping the serial port for the test
$(eval $(call TERM,kilomind-pi4emu-lean,--defsym PI4=1 --defsym NODOT=1 --defsym PI4EMU=1 --defsym LEAN=1 --defsym FORCE_W=1600 --defsym FORCE_H=720))
# Raspberry Pi 5 without the debug UART: for when the board is known to work
$(eval $(call TERM,kilomind-pi5-release,--defsym NOUART=1))

$(B)/toktest.img: test/toktest.S $(SRC)
	@mkdir -p $(B)
	$(AS) -I src --defsym VIRT=1 --defsym PRELOADED=1 -o $(B)/toktest.o test/toktest.S
	$(LD) -Ttext=0x80000 -e _start -o $(B)/toktest.elf $(B)/toktest.o
	$(OBJCOPY) -O binary $(B)/toktest.elf $(B)/toktest.bin
	python3 tools/trim.py $(B)/toktest.bin $@

$(B)/probe-qemu-tests.img: $(B)/probe-qemu-tests.bin
	python3 tools/trim.py $< $@

# Emulator tests: boot, screen, SD card (PIO and DMA), cores, fault recovery, scrolling
test: $(B)/probe-qemu.img $(B)/probe-qemu-tests.img $(B)/sdtest.img
	python3 test/run_qemu.py

# SD card image for the Pi 5: flash build/kilomind-pi5-probe-card.img.xz with Raspberry Pi Imager
image: $(B)/kilomind-pi5-probe-card.img.xz
$(B)/kilomind-pi5-probe-card.img: $(B)/probe.img $(B)/probe-gz.img tools/mkimage.py boot/config.txt
	python3 tools/mkimage.py --out $@ --kernel $(B)/probe.img --kernel-gz $(B)/probe-gz.img --test-mib 16
$(B)/kilomind-pi5-probe-card.img.xz: $(B)/kilomind-pi5-probe-card.img
	xz -T0 -6 -k -f $<

# Tests of the engine, the tokenizer and the terminal with the small models (QEMU virt).
# Needs models/Qwen3-0.6B-Q2_K.gguf and models/Qwen3-0.6B-IQ4_XS.gguf (see docs/models.md).
PY := .venv/bin/python
$(B)/q06-q2k.p5m: models/Qwen3-0.6B-Q2_K.gguf tools/convert.py tools/kquant.py
	$(PY) tools/convert.py $< $@ --ctx 512
$(B)/q06-iq4.p5m: models/Qwen3-0.6B-IQ4_XS.gguf tools/convert.py tools/kquant.py
	$(PY) tools/convert.py $< $@ --ctx 512
test-engine: $(B)/engtest.img $(B)/toktest.img $(B)/kilomind-virt.img $(B)/q06-q2k.p5m $(B)/q06-iq4.p5m $(B)/kilomind-virt-packed.img
	$(PY) test/run_tok.py $(B)/q06-q2k.p5m 300
	$(PY) test/run_engine.py $(B)/q06-q2k.p5m --ids 100,200,300,400 --layers 1
	$(PY) test/run_engine.py $(B)/q06-iq4.p5m --ids 100,200,300,400 --layers 1
	$(PY) test/run_engine.py $(B)/q06-q2k.p5m --text "What is the capital of France?" --gen 12
	$(PY) test/run_kilomind.py $(B)/q06-q2k.p5m --ask "What is the capital of France?" --expect "Paris" --shots test-term
	$(PY) test/run_kilomind.py $(B)/q06-q2k.p5m --usbkbd --ask "Is 7 > 5? (yes/no)" --expect "> Is 7 > 5? (yes/no)" --shots test-usb
	$(PY) test/run_kilomind.py $(B)/q06-q2k.p5m --kernel $(B)/kilomind-virt-packed.img --ask "What is the capital of France?" --expect "Paris" --shots test-packed

# Tests of the expert path: renumbered experts, experts left out, start state. Uses the first
# two layers of the 30B model (needs its GGUF file in models/, see docs/models.md). The text
# such a 2-layer model writes is nonsense; the numbers are compared with the reference.
M30 := models/Qwen3-30B-A3B-Instruct-2507-Q3_K_S-2.70bpw.gguf
$(B)/t30-2l.p5m: $(M30) tools/convert.py tools/kquant.py
	$(PY) -c "import json; json.dump({'order': [list(range(127, -1, -1))] * 48}, open('$(B)/reversed-order.json', 'w'))"
	$(PY) tools/convert.py $(M30) $@ --ctx 96 --layers 2 --stats $(B)/reversed-order.json --keep-experts 64
test-experts: $(B)/engtest.img $(B)/kilomind-virt.img $(B)/t30-2l.p5m
	$(PY) test/run_engine.py $(B)/t30-2l.p5m --text "What is the capital of France?" --layers 1
	$(PY) test/run_engine.py $(B)/t30-2l.p5m --ids 100,200,300,400
	$(PY) test/run_kilomind.py $(B)/t30-2l.p5m --ask "Hello there" --expect "context" --shots test-experts

size: all
	@ls -l $(B)/probe.img $(B)/probe-gz.img $(B)/probe-qemu.img

clean:
	rm -rf $(B)

# The files of both boot partitions, for the repository (release/README.md). The models are not included.
FW := boot/firmware
release: $(B)/kilomind-pi4-packed.img $(B)/kilomind-pi5-packed.img $(B)/kilomind-pi4-demo-packed.img $(B)/kilomind-pi4-selftalk-packed.img $(B)/kilomind-pi4-min-packed.img
	@mkdir -p release/pi4 release/pi5/overlays release/pi4-demo
	cp $(B)/kilomind-pi4-demo-packed.img release/pi4-demo/kernel_demo.img
	sed 's/^kernel=kernel_pk.img/kernel=kernel_demo.img/' boot/config-pi4.txt > release/pi4-demo/config.txt
	@mkdir -p release/pi4-selftalk
	cp $(B)/kilomind-pi4-selftalk-packed.img release/pi4-selftalk/kernel_selftalk.img
	sed 's/^kernel=kernel_pk.img/kernel=kernel_selftalk.img/' boot/config-pi4.txt > release/pi4-selftalk/config.txt
	@mkdir -p release/pi4-min
	cp $(B)/kilomind-pi4-min-packed.img release/pi4-min/kernel_min.img
	sed 's/^kernel=kernel_pk.img/kernel=kernel_min.img/' boot/config-pi4.txt > release/pi4-min/config.txt
	cp $(B)/kilomind-pi4-packed.img release/pi4/kernel_pk.img
	cp boot/config-pi4.txt release/pi4/config.txt
	cp $(FW)/start4.elf $(FW)/fixup4.dat $(FW)/bcm2711-rpi-4-b.dtb $(FW)/LICENCE.broadcom release/pi4/
	cp $(B)/kilomind-pi5-packed.img release/pi5/kernel_pk.img
	cp boot/config.txt release/pi5/config.txt
	cp $(FW)/bcm2712-rpi-5-b.dtb $(FW)/bcm2712d0-rpi-5-b.dtb $(FW)/COPYING.linux release/pi5/
	cp $(FW)/overlays/bcm2712d0.dtbo release/pi5/overlays/
	cd release && find . -type f ! -name SHA256SUMS ! -name README.md | sort | xargs sha256sum > SHA256SUMS

.PHONY: all size clean test test-engine test-experts image release
