// plat_virt.inc - what is specific to the QEMU "virt" test machine.
// The screen there is QEMU's "ramfb" device: a piece of guest RAM that QEMU
// shows as a picture once it has been told the address and format through the
// fw_cfg interface (numbers are big-endian there).

.ifndef VIRT_RAM_GB
.equ VIRT_RAM_GB, 3
.endif
.ifndef SCREEN_W
.equ SCREEN_W, 1920
.equ SCREEN_H, 1080
.endif

// plat_init: memory size and screen. Runs before the MMU is on.
plat_init:
    stp     x29, x30, [sp, #-96]!
    stp     x19, x20, [sp, #16]
    mov     w0, #0
    bl      uart_init
    mov     w0, #VIRT_RAM_GB
    str     w0, [x28, #V_RAMGB]
    LDI     x9, FWCFG_BASE
    mov     w0, #0x1900                 // select the list of files (key 0x0019)
    strh    w0, [x9, #8]
    bl      1f                          // number of files
    mov     w19, w0
    mov     w20, #0                     // key of "etc/ramfb"
2:  cbz     w19, 5f
    add     x10, sp, #32                // one entry: size, key, reserved, 56 bytes of name
    mov     w11, #64
3:  ldrb    w0, [x9]
    strb    w0, [x10], #1
    subs    w11, w11, #1
    b.ne    3b
    add     x10, sp, #40
    adr     x11, s_ramfb
4:  ldrb    w0, [x10], #1
    ldrb    w1, [x11], #1
    cmp     w0, w1
    b.ne    41f
    cbnz    w0, 4b
    ldrh    w20, [sp, #36]              // names match: remember the key
    rev16   w20, w20
41: sub     w19, w19, #1
    b       2b
5:  cbz     w20, 9f                     // no ramfb device: run without a screen
    add     x10, sp, #32                // the screen description, 28 bytes
    LDI     x0, FB_PA
    rev     x0, x0
    str     x0, [x10]
    LDI     w0, 0x34325258              // "XR24": 32 bits per pixel
    rev     w0, w0
    str     w0, [x10, #8]
    str     wzr, [x10, #12]
    LDI     w0, SCREEN_W
    rev     w1, w0
    str     w1, [x10, #16]
    lsl     w2, w0, #2
    rev     w1, w2
    str     w1, [x10, #24]
    LDI     w0, SCREEN_H
    rev     w1, w0
    str     w1, [x10, #20]
    add     x11, sp, #64                // the write request: control, length, address
    lsl     w0, w20, #16
    orr     w0, w0, #0x18               // select the file and write to it
    rev     w0, w0
    str     w0, [x11]
    mov     w0, #28
    rev     w0, w0
    str     w0, [x11, #4]
    rev     x0, x10
    str     x0, [x11, #8]
    str     wzr, [x9, #16]              // address of the request, high then low half
    rev     w0, w11
    str     w0, [x9, #20]
    LDI     x0, FB_PA
    str     x0, [x28, #V_FBPA]
    LDI     w0, SCREEN_W
    str     w0, [x28, #V_W]
    lsl     w0, w0, #2
    str     w0, [x28, #V_PITCH]
    LDI     w0, SCREEN_H
    str     w0, [x28, #V_H]
    mov     w0, #4
    str     w0, [x28, #V_BPP]
9:
.ifndef PRELOADED
    LDI     x9, PCI_ECAM                // SD host controller on PCI bus 0: give it an address
    mov     x10, #0
6:  add     x11, x9, x10, lsl #15
    ldr     w0, [x11, #8]               // class code in the top 24 bits
    lsr     w0, w0, #16
    mov     w1, #0x0805
    cmp     w0, w1
    b.eq    7f
    add     x10, x10, #1
    cmp     x10, #32
    b.lo    6b
    b       8f
7:  LDI     w0, SDHCI_BASE
    str     w0, [x11, #0x10]
    mov     w0, #6                      // memory access and DMA on
    strh    w0, [x11, #4]
8:
.endif
    ldp     x19, x20, [sp, #16]
    ldp     x29, x30, [sp], #96
    ret
1:  mov     w0, #0                      // read a 32-bit number from the data port
    mov     w1, #4
11: ldrb    w2, [x9]
    orr     w0, w2, w0, lsl #8
    subs    w1, w1, #1
    b.ne    11b
    ret
s_ramfb:    .asciz "etc/ramfb"
    .balign 4

plat_late:                              // nothing to do on this machine
    ret

.ifndef NOUSB
// kbd_start: find the USB controller on PCI bus 0, give it an address and
// start the keyboard on it.
kbd_start:
    stp     x29, x30, [sp, #-16]!
    LDI     x9, PCI_ECAM
    mov     x10, #0
1:  add     x11, x9, x10, lsl #15
    ldr     w0, [x11, #8]               // class 0x0c, subclass 0x03, interface 0x30: xHCI
    lsr     w0, w0, #8
    LDI     w1, 0x0c0330
    cmp     w0, w1
    b.eq    2f
    add     x10, x10, #1
    cmp     x10, #32
    b.lo    1b
    b       3f
2:  LDI     w0, XHCI_BASE
    str     w0, [x11, #0x10]
    str     wzr, [x11, #0x14]
    mov     w0, #6
    strh    w0, [x11, #4]
    LDI     x0, XHCI_BASE
    bl      usb_init
3:  ldp     x29, x30, [sp], #16
    ret
.endif
