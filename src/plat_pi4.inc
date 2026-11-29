// plat_pi4.inc - what is specific to the Raspberry Pi 4 besides plat_init
// (plat_pi5.inc): no fan pin; the USB keyboard is behind a PCIe link that the
// program has to bring up itself.

// plat_late: runs with the MMU on. Green LED (GPIO42) on: the program runs.
plat_late:
.ifndef LEAN                            // (lean: the LED is inside the owner's case)
    LDI     x9, 0xFE200000
    ldr     w0, [x9, #0x10]
    bic     w0, w0, #0x1c0
    orr     w0, w0, #0x40
    str     w0, [x9, #0x10]
    mov     w0, #0x400
    str     w0, [x9, #0x20]
.endif
    ret

.ifndef SERKBD
// kbd_start: bring up the PCIe link to the VL805 USB controller, have the
// firmware load that chip's own firmware, and look for a keyboard (usb_init;
// the Pi 4's USB 2 ports are behind a hub inside the VL805, which the driver
// handles). In the emulator a fault while trying is skipped.
kbd_start:
    stp     x29, x30, [sp, #-48]!
    stp     x19, x20, [sp, #16]
    stp     x21, x22, [sp, #32]
.ifndef SD_LEAN                         // (the emulator has no PCIe controller there: skip on a fault)
    adr     x3, 9f
    str     x3, [x28, #V_FAULT_PC]
    mov     x3, sp
    str     x3, [x28, #V_FAULT_SP]
.endif
    LDI     x19, PCIE4_BASE
    add     x20, x19, #0x4000           // the "misc" register block
    add     x21, x19, #0x9000
    ldr     w0, [x21, #0x210]           // reset control: bit 0 = reset line to the chip, bit 1 = bridge
    orr     w0, w0, #3
    str     w0, [x21, #0x210]
    mov     w0, #1
    bl      delay_ms
    ldr     w0, [x21, #0x210]
    bic     w0, w0, #2                  // bridge out of reset
    str     w0, [x21, #0x210]
    mov     w0, #1
    bl      delay_ms
    ldr     w0, [x20, #0x204]           // serial link circuit on
    bic     w0, w0, #0x08000000
    str     w0, [x20, #0x204]
    mov     w0, #1
    bl      delay_ms
    ldr     w0, [x20, #0x08]            // bridge may reach memory; 128-byte bursts; 2 GB of it
    orr     w0, w0, #0x3000
    bic     w0, w0, #0x300000
    and     w0, w0, #0x07ffffff
    orr     w0, w0, #0x80000000
    str     w0, [x20, #0x08]
    mov     w0, #16                     // inbound window: PCI address 0 = RAM address 0, 2 GB
    str     w0, [x20, #0x34]
    str     wzr, [x20, #0x38]
    ldr     w0, [x20, #0x2c]            // the two other inbound windows off
    bic     w0, w0, #0x1f
    str     w0, [x20, #0x2c]
    ldr     w0, [x20, #0x3c]
    bic     w0, w0, #0x1f
    str     w0, [x20, #0x3c]
    ldr     w0, [x19, #0x43c]           // the bridge calls itself a PCI-to-PCI bridge
    and     w0, w0, #0xff000000
    LDI     w1, 0x060400
    orr     w0, w0, w1
    str     w0, [x19, #0x43c]
    LDI     w0, 0xc0000000              // outbound window: CPU address 0x6_0000_0000 = PCI 0xC000_0000, 64 MB
    str     w0, [x20, #0x0c]
    str     wzr, [x20, #0x10]
    LDI     w0, 0x03f00000
    str     w0, [x20, #0x70]
    mov     w0, #6
    str     w0, [x20, #0x80]
    str     w0, [x20, #0x84]
    ldr     w0, [x19, #0x188]           // little-endian data
    bic     w0, w0, #0xc
    str     w0, [x19, #0x188]
    ldr     w0, [x21, #0x210]           // let the chip out of reset and wait for the link
    bic     w0, w0, #1
    str     w0, [x21, #0x210]
    mov     w22, #500
1:  mov     w0, #1
    bl      delay_ms
    ldr     w0, [x20, #0x68]
    and     w1, w0, #0x30
    cmp     w1, #0x30
    b.eq    2f
    subs    w22, w22, #1
    b.ne    1b
    b       9f
2:  LDI     w0, 0x00010100              // bridge: bus 1 is behind it, memory window, memory and master on
    str     w0, [x19, #0x18]
    LDI     w0, 0xc000c000
    str     w0, [x19, #0x20]
    ldr     w0, [x19, #0x04]
    orr     w0, w0, #6
    str     w0, [x19, #0x04]
    mov     w0, #0x100000               // configuration space of device 1:0.0
    str     w0, [x21]
    add     x22, x19, #0x8000
    ldr     w0, [x22]
    LDI     w0, 0xc0000004
    str     w0, [x22, #0x10]
    str     wzr, [x22, #0x14]
    ldr     w0, [x22, #0x04]
    orr     w0, w0, #6
    str     w0, [x22, #0x04]
    adr     x0, tpl_vl805               // this board keeps the VL805's firmware in the boot EEPROM:
    adr     x1, mboxbuf2                // the Pi's firmware loads it into the chip on request
    bl      mbox_send
    mov     w0, #200
    bl      delay_ms
    LDI     x0, 0x600000000
    ldr     w1, [x0]
    bl      usb_init
9:
.ifndef SD_LEAN
    str     xzr, [x28, #V_FAULT_PC]
.endif
    ldp     x21, x22, [sp, #32]
    ldp     x19, x20, [sp, #16]
    ldp     x29, x30, [sp], #48
    ret

tpl_vl805:
    .word   tpl_vl805_end - tpl_vl805, 0
    PTAG    0x00030058, 4, 4            // "the xHCI controller was reset": bus 1, device 0, function 0
    .word   0x100000
    .word   0
tpl_vl805_end:
.endif
