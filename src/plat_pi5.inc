// plat_pi5.inc - what is specific to the Raspberry Pi 5: memory size, UART
// clock and screen come from the firmware mailbox; the fan pin is on RP1.
// The Pi 4 build (PI4) uses plat_init and the firmware requests from here and
// has its own plat_late and kbd_start in plat_pi4.inc.

// plat_init: runs before the MMU is on.
plat_init:
    stp     x29, x30, [sp, #-32]!
    str     x19, [sp, #16]
.ifndef NOUART
    adr     x3, 1f                      // if touching the UART faults, go on without it
    str     x3, [x28, #V_FAULT_PC]
    mov     x3, sp
    str     x3, [x28, #V_FAULT_SP]
    mov     w0, #0
    bl      uart_init
1:  str     xzr, [x28, #V_FAULT_PC]
.endif
    adr     x0, tpl_info
    adr     x1, mboxbuf
    bl      mbox_send
    str     w0, [x28, #V_MBERR]
    adr     x19, mboxbuf
.ifndef NOUART
    ldr     x0, [x28, #V_UART]
    cbz     x0, 1f
    ldr     w0, [x19, #I_UARTCLK]
    bl      uart_init
.endif
1:  ldr     w0, [x19, #I_REV]           // RAM size is coded in the board revision
    ubfx    w1, w0, #20, #3
    subs    w1, w1, #2
    csel    w1, wzr, w1, lo
    mov     w2, #1
    lsl     w2, w2, w1
.ifndef LEAN
    ldr     w3, [x28, #V_MBERR]
    cmp     w3, #0
    mov     w4, #4                      // no answer from the firmware: assume 4 GB
    csel    w2, w2, w4, eq
    cmp     w2, #16
    mov     w4, #16
    csel    w2, w2, w4, ls
.endif
    str     w2, [x28, #V_RAMGB]
.ifndef LEAN                            // (lean: config.txt has force_turbo, the CPU is at its top clock)
    ldr     w1, [x19, #I_ARMCLK]        // CPU below its top clock: ask for the top
    ldr     w2, [x19, #I_ARMMAX]
    cmp     w1, w2
    b.hs    1f
    adr     x0, tpl_setclk
    str     w2, [x0, #C_RATE]
    adr     x1, mboxbuf2
    bl      mbox_send
.endif
1:  ldr     w0, [x19, #I_DISPW]         // screen in the size the firmware reports
    ldr     w1, [x19, #I_DISPH]
.ifndef LEAN
    sub     w2, w0, #640
    cmp     w2, #(4096 - 640)
    b.hi    1f
    sub     w2, w1, #480
    cmp     w2, #(2160 - 480)
    b.ls    2f
1:  mov     w0, #1280
    mov     w1, #720
2:
.endif
.ifdef FORCE_W
    LDI     w0, FORCE_W
    LDI     w1, FORCE_H
.endif
    adr     x2, tpl_fb
    str     w0, [x2, #F_W]
    str     w1, [x2, #F_H]
    str     w0, [x2, #F_VW]
    str     w1, [x2, #F_VH]
    str     w0, [x28, #V_W]
    str     w1, [x28, #V_H]
    mov     x0, x2
    adr     x1, mboxbuf2
    bl      mbox_send
    cbnz    w0, 3f
    adr     x2, mboxbuf2
    ldr     w0, [x2, #F_BASE]
    and     w0, w0, #0x3fffffff
    ldr     w1, [x2, #F_PITCH]
    cbz     w0, 3f
    cbz     w1, 3f
    ldr     w3, [x2, #F_DEPTH]          // use the depth the firmware really set
    lsr     w3, w3, #3
    str     w3, [x28, #V_BPP]
    cmp     w3, #2
    ccmp    w3, #4, #4, ne
    b.ne    3f
    str     x0, [x28, #V_FBPA]
    str     w1, [x28, #V_PITCH]
    ldr     w0, [x2, #F_W]
    ldr     w1, [x2, #F_H]
    str     w0, [x28, #V_W]
    str     w1, [x28, #V_H]
3:  ldr     x19, [sp, #16]
    ldp     x29, x30, [sp], #32
    ret

.ifndef PI4
// plat_late: runs with the MMU on. Switches the fan on (pin low) if RP1 can
// be reached. A fault while trying is skipped.
plat_late:
    stp     x29, x30, [sp, #-16]!
    adr     x3, 1f
    str     x3, [x28, #V_FAULT_PC]
    mov     x3, sp
    str     x3, [x28, #V_FAULT_SP]
    LDI     x9, RP1_BASE
    ldr     w1, [x9]
    LDI     w2, 0x20001927
    cmp     w1, w2
    b.ne    1f
    LDI     x9, RP1_GPIO2_RIO
    mov     w1, #(1 << FAN_BIT)
    mov     x2, #0x3000                 // "clear bits" view: output level low
    str     w1, [x9, x2]
    add     x4, x9, #0x2000             // "set bits" view: output enabled
    str     w1, [x4, #4]
    LDI     x9, RP1_GPIO2_PAD
    ldr     w5, [x9, #(FAN_BIT * 4 + 4)]
    bic     w5, w5, #0x80
    bic     w5, w5, #0x0c
    orr     w5, w5, #0x40
    str     w5, [x9, #(FAN_BIT * 4 + 4)]
    LDI     x9, RP1_GPIO2_IO
    ldr     w5, [x9, #(FAN_BIT * 8 + 4)]
    bic     w5, w5, #0x1f
    bic     w5, w5, #0x3f000
    add     w5, w5, #5                  // function 5: plain GPIO
    str     w5, [x9, #(FAN_BIT * 8 + 4)]
1:  str     xzr, [x28, #V_FAULT_PC]
    ldp     x29, x30, [sp], #16
    ret

// kbd_start: look for a keyboard on the first USB controller of RP1, then on
// the second. A fault while trying (RP1 not reachable) is skipped.
kbd_start:
    stp     x29, x30, [sp, #-16]!
    adr     x3, 1f
    str     x3, [x28, #V_FAULT_PC]
    mov     x3, sp
    str     x3, [x28, #V_FAULT_SP]
    LDI     x0, XHCI0_BASE
    bl      usb_init
    cbz     w0, 1f
    LDI     x0, XHCI1_BASE
    bl      usb_init
1:  str     xzr, [x28, #V_FAULT_PC]
    ldp     x29, x30, [sp], #16
    ret

.endif

// ---- firmware requests
tpl_info:
    .word   tpl_info_end - tpl_info, 0
    PTAG    0x00010002, 4, 0            // board revision
i_rev:      .word 0
.ifndef NOUART
    PTAG    0x00030002, 8, 4            // clock rate: UART
            .word 2
i_uartclk:  .word 0
.endif
.ifndef LEAN
    PTAG    0x00030002, 8, 4            // clock rate: CPU
            .word 3
i_armclk:   .word 0
    PTAG    0x00030004, 8, 4            // highest CPU clock rate
            .word 3
i_armmax:   .word 0
.endif
    PTAG    0x00040003, 8, 0            // size of the display
i_dispw:    .word 0
i_disph:    .word 0
    .word   0
tpl_info_end:
.equ I_REV,     i_rev - tpl_info
.ifndef NOUART
.equ I_UARTCLK, i_uartclk - tpl_info
.endif
.ifndef LEAN
.equ I_ARMCLK,  i_armclk - tpl_info
.equ I_ARMMAX,  i_armmax - tpl_info
.endif
.equ I_DISPW,   i_dispw - tpl_info
.equ I_DISPH,   i_disph - tpl_info

tpl_fb:                                 // same tag order as Circle uses on the Pi 5
    .word   tpl_fb_end - tpl_fb, 0
    PTAG    0x00048003, 8, 8            // physical size
f_w:        .word 0
f_h:        .word 0
    PTAG    0x00048004, 8, 8            // virtual size
f_vw:       .word 0
f_vh:       .word 0
    PTAG    0x00048005, 4, 4            // bits per pixel
f_depth:    .word 16
    PTAG    0x00048009, 8, 8            // virtual offset
            .word 0, 0
    PTAG    0x00040001, 8, 4            // allocate
f_base:     .word 0
            .word 0
    PTAG    0x00040008, 4, 0            // bytes per line
f_pitch:    .word 0
    .word   0
tpl_fb_end:
.equ F_W,       f_w - tpl_fb
.equ F_H,       f_h - tpl_fb
.equ F_VW,      f_vw - tpl_fb
.equ F_VH,      f_vh - tpl_fb
.equ F_DEPTH,   f_depth - tpl_fb
.equ F_BASE,    f_base - tpl_fb
.equ F_PITCH,   f_pitch - tpl_fb

.ifndef LEAN
tpl_setclk:
    .word   tpl_setclk_end - tpl_setclk, 0
    PTAG    0x00038002, 12, 12          // set clock rate: CPU
            .word 3
c_rate:     .word 0
            .word 0
    .word   0
tpl_setclk_end:
.equ C_RATE,    c_rate - tpl_setclk
.endif
