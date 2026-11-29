// usbkbd.inc - one USB keyboard on an xHCI controller, polled.
//
// Deliberately small: no hubs, no hot-plug (the keyboard must be plugged in
// at power-on), boot protocol only (8-byte reports, no report parsing), no
// interrupts. US layout.
//
// All controller data structures live in one 64 KB area (usbmem). The CPU
// touches it only through the uncached view; the controller sees it at
// "physical address + USB_DMA_OFF".

.equ U_DCBAA,    0x0000                 // device context pointers
.equ U_ERST,     0x0800                 // event ring segment table (one entry)
.equ U_SCRPTR,   0x0900                 // scratchpad page pointers
.equ U_CMD,      0x1000                 // command ring
.equ U_EVT,      0x2000                 // event ring, 256 entries
.equ U_EP0,      0x3000                 // transfer ring of the control endpoint
.equ U_KBD,      0x7000                 // transfer ring of the keyboard endpoint: 15 + link
.equ U_INCTX,    0x4000                 // input context
.equ U_DEVCTX,   0x5000                 // device context
.equ U_BUF,      0x6000                 // descriptor buffer; 15 report buffers at +0x100
.equ U_SCRATCH,  0x8000                 // up to 8 scratchpad pages
.equ U_EP0B,     0x10000                // control ring and device context of a device behind a hub
.equ U_DEVCTXB,  0x11000                // (the hub keeps the first pair)
.equ USBMEM_SIZE, 0x10000
.equ KBD_TRBS,   15

// USTEP n: remember how far the set-up got. V_UD3 holds the last four step
// numbers, newest in the low byte; the Pi 4 build shows it on screen.
//   1 controller reset   2 memory set up   3 running   4 root port has a device   5 port enabled
//   6 slot   7 address   8 device descriptor   9 configuration read   10 keyboard interface   11 keyboard runs
//   20 hub configured   21 hub descriptor   22 hub ports powered   23 hub port has a device   24 that port enabled
// W64: a 64-bit controller register is written as two 32-bit halves, low one
// first. The PCIe bridge of the Raspberry Pi 4 does not pass 64-bit accesses
// (found on the board: commands got no answer), and this is also how Linux does it.
.macro W64 reg, base, off
    str     w\reg, [\base, #\off]
    lsr     x18, x\reg, #32
    str     w18, [\base, #(\off + 4)]
.endm

.macro USTEP n                          // was: remember the step for a report on screen; now nothing
.endm

.equ TRB_NORMAL,     1 << 10
.equ TRB_SETUP,      2 << 10
.equ TRB_DATA,       3 << 10
.equ TRB_STATUS,     4 << 10
.equ TRB_LINK,       6 << 10
.equ TRB_ENABLE_SLOT, 9 << 10
.equ TRB_ADDRESS,    11 << 10
.equ TRB_CONFIG_EP,  12 << 10
.equ TRB_EVAL_CTX,   13 << 10
.equ X_DATA_IN,      TRB_DATA | (1 << 16) | 1       // data stage, device to host
.equ X_PORT_ACK,     (1 << 9) | 0x00fe0000          // port power on, all change bits acknowledged
.equ X_EP_SIZES,     8 | (8 << 16)                  // average and largest transfer: 8 bytes

// x_event: fetch the next event if there is one. Returns w0 = 0 and x1 =
// parameter, w2 = status, w3 = control; or w0 = 1 if the event ring is empty.
// Clobbers x4-x7.
x_event:
    ldr     x4, [x28, #V_XMEM]
    ldr     w5, [x28, #V_XEVT]
    add     x6, x4, #U_EVT
    add     x6, x6, x5, lsl #4
    ldr     w3, [x6, #12]
    ldr     w7, [x28, #V_XCCS]
    eor     w7, w7, w3
    tbnz    w7, #0, 1f                  // cycle bit not ours yet: nothing new
    ldr     x1, [x6]
    ldr     w2, [x6, #8]
    add     w5, w5, #1
    and     w5, w5, #255
    str     w5, [x28, #V_XEVT]
    cbnz    w5, 2f
    ldr     w7, [x28, #V_XCCS]          // wrapped: the controller's cycle bit flips
    eor     w7, w7, #1
    str     w7, [x28, #V_XCCS]
2:  ldr     x6, [x28, #V_XBUS]          // tell the controller how far we have read
    add     x6, x6, #U_EVT
    add     x6, x6, x5, lsl #4
    orr     x6, x6, #8
    ldr     x7, [x28, #V_XRT]
    W64     6, x7, 0x38
    mov     w0, #0
    ret
1:  mov     w0, #1
    ret

// x_wait: w0 = event type to wait for (32 transfer, 33 command done).
// Other events are dropped. Returns w0 = completion code (1 = success), x1,
// w2, w3 as x_event; w0 = 0 after 2 seconds without it.
x_wait:
    stp     x29, x30, [sp, #-32]!
    stp     x19, x20, [sp, #16]
    mov     w19, w0
    mrs     x20, cntpct_el0
    ldr     x0, [x28, #V_FRQ]
    add     x20, x20, x0, lsl #1
1:  bl      x_event
    cbnz    w0, 2f
    ubfx    w4, w3, #10, #6
    cmp     w4, w19
    b.ne    1b
    lsr     w0, w2, #24
    b       3f
2:  mrs     x0, cntpct_el0
    cmp     x0, x20
    b.lo    1b
    mov     w0, #0
3:  ldp     x19, x20, [sp, #16]
    ldp     x29, x30, [sp], #32
    ret

// x_cmd: x0 = parameter, w1 = control word of a command (without cycle bit).
// Returns w0 = 0 if it succeeded, w1 = slot number from the answer.
x_cmd:
    stp     x29, x30, [sp, #-16]!
    ldr     x4, [x28, #V_XMEM]
    ldr     w5, [x28, #V_XCMDI]
    add     x6, x4, #U_CMD
    add     x6, x6, x5, lsl #4
    str     x0, [x6]
    str     wzr, [x6, #8]
    orr     w1, w1, #1
    str     w1, [x6, #12]
    add     w5, w5, #1
    str     w5, [x28, #V_XCMDI]
    dsb     sy
    ldr     x7, [x28, #V_XDB]
    str     wzr, [x7]                   // doorbell 0: commands
    mov     w0, #33
    bl      x_wait
    lsr     w1, w3, #24
    cmp     w0, #1
    cset    w0, ne
    ldp     x29, x30, [sp], #16
    ret

// x_ctrl: control transfer on the default endpoint.
// w0 = request type, w1 = request, w2 = value, w3 = index, w4 = data length.
// Data (device to host) arrives in U_BUF. Returns w0 = 0 if it succeeded.
x_ctrl:
    stp     x29, x30, [sp, #-16]!
    ldr     x9, [x28, #V_XMEM]
    ldr     w10, [x28, #V_XEP0I]
    ldr     w11, [x28, #V_XEP0]
    add     x11, x9, x11
    add     x11, x11, x10, lsl #4
    orr     x5, x0, x1, lsl #8          // the 8 setup bytes
    orr     x5, x5, x2, lsl #16
    orr     x5, x5, x3, lsl #32
    orr     x5, x5, x4, lsl #48
    str     x5, [x11]
    mov     w5, #8
    str     w5, [x11, #8]
    mov     w5, #(TRB_SETUP | (1 << 6) | 1)     // setup data is in the TRB itself
    cbz     w4, 1f
    orr     w5, w5, #(3 << 16)                  // a data stage towards the host follows
1:  str     w5, [x11, #12]
    add     x11, x11, #16
    add     w10, w10, #1
    cbz     w4, 2f
    ldr     x5, [x28, #V_XBUS]
    add     x5, x5, #U_BUF
    str     x5, [x11]
    str     w4, [x11, #8]
    LDI     w5, X_DATA_IN
    str     w5, [x11, #12]
    add     x11, x11, #16
    add     w10, w10, #1
2:  str     xzr, [x11]
    str     wzr, [x11, #8]
    mov     w5, #(TRB_STATUS | (1 << 5) | 1)    // tell us when it is done
    cbnz    w4, 3f
    orr     w5, w5, #(1 << 16)                  // no data stage: status comes from the device
3:  str     w5, [x11, #12]
    add     w10, w10, #1
    str     w10, [x28, #V_XEP0I]
    dsb     sy
    ldr     x7, [x28, #V_XDB]
    ldr     w6, [x28, #V_XSLOT]
    mov     w5, #1
    str     w5, [x7, x6, lsl #2]        // doorbell of the slot, endpoint 1
    mov     w0, #32
    bl      x_wait
    cmp     w0, #1
    mov     w1, #13                     // a short packet is fine too
    ccmp    w0, w1, #4, ne
    cset    w0, ne
    ldp     x29, x30, [sp], #16
    ret

// x_wait_bit: x0 = register, w1 = mask, w2 = value wanted. Waits up to one
// second for (register & mask) == value. Returns w0 = 0 if it happened.
x_wait_bit:
    mrs     x3, cntpct_el0
    ldr     x4, [x28, #V_FRQ]
    add     x3, x3, x4
1:  ldr     w4, [x0]
    and     w4, w4, w1
    cmp     w4, w2
    b.eq    2f
    mrs     x4, cntpct_el0
    cmp     x4, x3
    b.lo    1b
    mov     w0, #1
    ret
2:  mov     w0, #0
    ret

// usb_init: x0 = xHCI controller registers. Starts the controller and looks
// for a keyboard on its ports. Returns w0 = 0 if a keyboard is ready.
usb_init:
    stp     x29, x30, [sp, #-64]!
    stp     x19, x20, [sp, #16]
    stp     x21, x22, [sp, #32]
    stp     x23, x24, [sp, #48]
    mov     x19, x0
    ldrb    w1, [x19]
    add     x20, x19, x1                // operational registers
    str     x20, [x28, #V_XOP]
    ldr     w1, [x19, #0x14]
    and     w1, w1, #~3
    add     x1, x19, x1
    str     x1, [x28, #V_XDB]
    ldr     w1, [x19, #0x18]
    and     w1, w1, #~31
    add     x1, x19, x1
    str     x1, [x28, #V_XRT]
    ldr     w1, [x19, #0x10]            // context size: 32 or 64 bytes
    tst     w1, #4
    mov     w2, #5
    cinc    w2, w2, ne
    str     w2, [x28, #V_XCSZ]
    adr     x1, usbmem
    ldr     x2, [x28, #V_NCOFF]
    add     x2, x1, x2
    str     x2, [x28, #V_XMEM]
    LDI     x3, USB_DMA_OFF
    add     x1, x1, x3
    str     x1, [x28, #V_XBUS]
    mov     x0, x2                      // all structures start as zero
    mov     w1, #(USBMEM_SIZE / 4)
    bl      vzero

    add     x0, x20, #4                 // wait until the controller is ready, stop it, reset it
    mov     w1, #(1 << 11)
    mov     w2, #0
    bl      x_wait_bit
    cbnz    w0, 9f
    ldr     w1, [x20]
    bic     w1, w1, #1
    str     w1, [x20]
    add     x0, x20, #4
    mov     w1, #1
    mov     w2, #1
    bl      x_wait_bit
    mov     w1, #2
    str     w1, [x20]
    mov     x0, x20
    mov     w1, #2
    mov     w2, #0
    bl      x_wait_bit
    cbnz    w0, 9f
    add     x0, x20, #4
    mov     w1, #(1 << 11)
    mov     w2, #0
    bl      x_wait_bit
    cbnz    w0, 9f

    ldr     x21, [x28, #V_XMEM]
    ldr     x22, [x28, #V_XBUS]
    ldr     w1, [x19, #4]               // device slots: as many as the controller has, up to 8
    and     w1, w1, #0xff
    mov     w2, #8
    cmp     w1, w2
    csel    w1, w1, w2, lo
    str     w1, [x20, #0x38]
    ldr     w1, [x19, #8]               // scratchpad pages the controller wants
    ubfx    w2, w1, #21, #5
    lsr     w1, w1, #27
    orr     w1, w1, w2, lsl #5
    USTEP   1
    cmp     w1, #224
    b.hi    9f
    cbz     w1, 2f
    LDI     x2, USB_SCRATCH_PA          // the pages are the controller's own; they start as zero
    ldr     x3, [x28, #V_NCOFF]
    add     x2, x2, x3
    lsl     w3, w1, #9
0:  str     xzr, [x2], #8
    subs    w3, w3, #1
    b.ne    0b
    add     x2, x21, #U_SCRPTR
    LDI     x3, USB_SCRATCH_PA + USB_DMA_OFF
1:  str     x3, [x2], #8
    add     x3, x3, #4096
    subs    w1, w1, #1
    b.ne    1b
    add     x3, x22, #U_SCRPTR
    str     x3, [x21, #U_DCBAA]
2:  add     x1, x22, #U_DCBAA
    W64     1, x20, 0x30
    add     x1, x22, #U_CMD
    orr     x1, x1, #1
    W64     1, x20, 0x18
    add     x1, x22, #U_EVT             // event ring: one segment of 256 entries
    add     x2, x21, #U_ERST
    str     x1, [x2]
    mov     w3, #256
    str     x3, [x2, #8]
    ldr     x4, [x28, #V_XRT]
    mov     w3, #1
    str     w3, [x4, #0x28]
    W64     1, x4, 0x38
    add     x1, x22, #U_ERST
    W64     1, x4, 0x30
    str     wzr, [x28, #V_XEVT]
    mov     w1, #1
    str     w1, [x28, #V_XCCS]
    str     wzr, [x28, #V_XCMDI]
    dsb     sy
    mov     w1, #1                      // run
    str     w1, [x20]
    add     x0, x20, #4
    mov     w1, #1
    mov     w2, #0
    bl      x_wait_bit
    cbnz    w0, 9f
    USTEP   3
    mov     w0, #200                    // give the ports time to see their devices
    bl      delay_ms

    mov     w1, #U_EP0                  // a device on a root port uses the first ring and context
    str     w1, [x28, #V_XEP0]
    mov     w1, #U_DEVCTX
    str     w1, [x28, #V_XDCTX]
    ldr     w23, [x19, #4]
    lsr     w23, w23, #24               // number of ports
    mov     w24, #1
3:  cmp     w24, w23
    b.hi    9f
    add     x21, x20, #0x400
    sub     w1, w24, #1
    add     x21, x21, x1, lsl #4        // this port's status register
    ldr     w1, [x21]
    tbz     w1, #0, 5f                  // nothing connected
    USTEP   4
    mov     w1, #((1 << 9) | (1 << 4))  // keep the power on, reset the port
    str     w1, [x21]
    mov     x0, x21
    mov     w1, #(1 << 21)
    mov     w2, #(1 << 21)
    bl      x_wait_bit
    LDI     w1, X_PORT_ACK              // acknowledge the change bits
    str     w1, [x21]
    mov     w0, #20
    bl      delay_ms
    ldr     w1, [x21]
    tbz     w1, #1, 5f                  // port not enabled
    USTEP   5
    ubfx    w1, w1, #10, #4             // speed
    str     wzr, [x28, #V_XROUTE]
    str     wzr, [x28, #V_XTTS]
    mov     w0, w24
    bl      usb_device
    cbz     w0, 8f
5:  add     w24, w24, #1
    b       3b
9:  mov     w0, #1
8:  ldp     x23, x24, [sp, #48]
    ldp     x21, x22, [sp, #32]
    ldp     x19, x20, [sp, #16]
    ldp     x29, x30, [sp], #64
    ret

// usb_device: w0 = port, w1 = speed. Sets the device up and, if it is a boot
// keyboard, starts its report endpoint. Returns w0 = 0 for a keyboard.
usb_device:
    stp     x29, x30, [sp, #-80]!
    stp     x19, x20, [sp, #16]
    stp     x21, x22, [sp, #32]
    stp     x23, x24, [sp, #48]
    stp     x25, x26, [sp, #64]
    mov     w19, w0
    mov     w20, w1
    ldr     x21, [x28, #V_XMEM]
    ldr     x22, [x28, #V_XBUS]
    ldr     w23, [x28, #V_XCSZ]
    mov     x0, #0
    mov     w1, #TRB_ENABLE_SLOT
    bl      x_cmd
    cbnz    w0, 9f
    str     w1, [x28, #V_XSLOT]
    mov     w24, w1
    USTEP   6
    add     x0, x21, #U_INCTX           // fresh contexts and control ring
    mov     w1, #(0x2000 / 4)
    bl      vzero
    ldr     w0, [x28, #V_XEP0]
    add     x0, x21, x0
    mov     w1, #(0x800 / 4)
    bl      vzero
    str     wzr, [x28, #V_XEP0I]
    ldr     w1, [x28, #V_XDCTX]
    add     x1, x22, x1
    add     x2, x21, #U_DCBAA
    str     x1, [x2, x24, lsl #3]
    add     x25, x21, #U_INCTX
    mov     w1, #3                      // we fill in the slot and endpoint 0
    str     w1, [x25, #4]
    mov     x2, #1
    lsl     x2, x2, x23                 // context size
    add     x3, x25, x2                 // slot context
    mov     w1, #(1 << 27)
    orr     w1, w1, w20, lsl #20
    ldr     w4, [x28, #V_XROUTE]        // behind a hub: the hub's port, and for a slow device
    orr     w1, w1, w4                  // behind a fast hub who translates for it
    str     w1, [x3]
    lsl     w1, w19, #16
    str     w1, [x3, #4]
    ldr     w4, [x28, #V_XTTS]
    str     w4, [x3, #8]
    add     x3, x3, x2                  // endpoint 0 context
    mov     w26, #8                     // packet size: 8 for low and full speed, 64 high, 512 super
    cmp     w20, #3
    mov     w1, #64
    csel    w26, w1, w26, eq
    mov     w1, #512
    csel    w26, w1, w26, hi
    mov     w1, #((3 << 1) | (4 << 3))  // three tries, control endpoint
    orr     w1, w1, w26, lsl #16
    str     w1, [x3, #4]
    ldr     w1, [x28, #V_XEP0]
    add     x1, x22, x1
    orr     x1, x1, #1
    str     x1, [x3, #8]
    mov     w1, #8
    str     w1, [x3, #16]
    dsb     sy
    add     x0, x22, #U_INCTX
    lsl     w1, w24, #24
    mov     w2, #TRB_ADDRESS
    orr     w1, w1, w2
    bl      x_cmd
    cbnz    w0, 9f

    USTEP   7
    mov     w0, #0x80                   // first 8 bytes of the device descriptor
    mov     w1, #6
    mov     w2, #0x100
    mov     w3, #0
    mov     w4, #8
    bl      x_ctrl
    cbnz    w0, 9f
    USTEP   8
    add     x1, x21, #U_BUF
    ldrb    w1, [x1, #7]                // the device's real packet size on endpoint 0
    cmp     w20, #1
    ccmp    w1, w26, #4, eq
    b.eq    1f
    mov     w2, #2                      // full-speed device with another size: tell the controller
    str     w2, [x25, #4]
    mov     x2, #2
    lsl     x2, x2, x23
    add     x3, x25, x2
    mov     w2, #((3 << 1) | (4 << 3))
    orr     w2, w2, w1, lsl #16
    str     w2, [x3, #4]
    dsb     sy
    add     x0, x22, #U_INCTX
    lsl     w1, w24, #24
    mov     w2, #TRB_EVAL_CTX
    orr     w1, w1, w2
    bl      x_cmd
    cbnz    w0, 9f

1:  add     x1, x21, #U_BUF
    ldrb    w1, [x1, #4]                // device class 9: a hub. Look behind it (one level only)
    cmp     w1, #9
    b.ne    11f
    ldr     w1, [x28, #V_XROUTE]
    cbnz    w1, 9f
    mov     w0, w19
    mov     w1, w20
    mov     w2, w24
    bl      usb_hub
    b       8f
11: mov     w0, #0x80                   // configuration descriptor with everything behind it
    mov     w1, #6
    mov     w2, #0x200
    mov     w3, #0
    mov     w4, #255
    bl      x_ctrl
    cbnz    w0, 9f
    USTEP   9
    add     x9, x21, #U_BUF
    ldrh    w10, [x9, #2]               // total length
    cmp     w10, #255
    mov     w1, #255
    csel    w10, w10, w1, lo
    ldrb    w25, [x9, #5]               // configuration number
    mov     w11, #0                     // position
    mov     w12, #0                     // 1 while inside a boot keyboard interface
    mov     w26, #0                     // endpoint address found
2:  add     w1, w11, #2
    cmp     w1, w10
    b.hi    4f
    add     x13, x9, x11
    ldrb    w1, [x13]                   // length of this descriptor
    cbz     w1, 4f
    ldrb    w2, [x13, #1]
    cmp     w2, #4
    b.ne    3f
    ldrb    w14, [x13, #2]              // interface number
    ldrb    w3, [x13, #5]
    ldrb    w4, [x13, #6]
    ldrb    w5, [x13, #7]
    cmp     w3, #3                      // class HID, subclass boot, protocol keyboard
    ccmp    w4, #1, #0, eq
    ccmp    w5, #1, #0, eq
    cset    w12, eq
    csel    w15, w14, w15, eq
    b       31f
3:  cmp     w2, #5
    ccmp    w12, #1, #0, eq
    b.ne    31f
    ldrb    w3, [x13, #2]
    ldrb    w4, [x13, #3]
    tbz     w3, #7, 31f                 // must be an IN endpoint
    and     w4, w4, #3
    cmp     w4, #3                      // of the interrupt kind
    b.ne    31f
    mov     w26, w3
    ldrh    w16, [x13, #4]              // packet size
    ldrb    w17, [x13, #6]              // polling interval
    b       4f
31: add     w11, w11, w1
    b       2b
4:  cbnz    w26, 41f
    mov     w0, #0                      // Not a keyboard. Choose its configuration all the same: a
    mov     w1, #9                      // device with an address but no configuration may only draw
    mov     w2, w25                     // a small current, and the owner's panel takes its power
    mov     w3, #0                      // through its touch controller, which is such a device
    mov     w4, #0                      // (found on the board: the screen went dark)
    bl      x_ctrl
    b       9f
41: USTEP   10
    stp     w15, w16, [sp, #-16]!
    str     w17, [sp, #8]
    mov     w0, #0                      // choose the configuration
    mov     w1, #9
    mov     w2, w25
    mov     w3, #0
    mov     w4, #0
    bl      x_ctrl
    ldr     w17, [sp, #8]
    ldp     w15, w16, [sp], #16
    cbnz    w0, 9f

    and     w1, w26, #15                // the endpoint's context number
    lsl     w1, w1, #1
    add     w26, w1, #1
    str     w26, [x28, #V_XDCI]
    add     x25, x21, #U_INCTX
    mov     w1, #1
    lsl     w1, w1, w26
    orr     w1, w1, #1
    str     w1, [x25, #4]               // slot context and the new endpoint
    mov     x2, #1
    lsl     x2, x2, x23
    add     x3, x25, x2
    lsl     w1, w26, #27
    orr     w1, w1, w20, lsl #20
    ldr     w4, [x28, #V_XROUTE]
    orr     w1, w1, w4
    str     w1, [x3]
    add     w4, w26, #1
    lsl     x4, x4, x23
    add     x3, x25, x4                 // its endpoint context
    cmp     w20, #3                     // interval code: high speed uses the value minus 1,
    b.hs    5f                          // slower devices milliseconds as a power of two (3 = 1 ms)
    clz     w1, w17
    mov     w2, #31
    sub     w1, w2, w1
    add     w17, w1, #4
5:  sub     w17, w17, #1
    lsl     w1, w17, #16
    str     w1, [x3]
    mov     w1, #((3 << 1) | (7 << 3))  // three tries, interrupt IN
    orr     w1, w1, w16, lsl #16
    str     w1, [x3, #4]
    add     x1, x22, #U_KBD
    orr     x1, x1, #1
    str     x1, [x3, #8]
    LDI     w1, X_EP_SIZES
    str     w1, [x3, #16]
    dsb     sy
    stp     w15, w16, [sp, #-16]!
    add     x0, x22, #U_INCTX
    lsl     w1, w24, #24
    mov     w2, #TRB_CONFIG_EP
    orr     w1, w1, w2
    bl      x_cmd
    ldp     w15, w16, [sp], #16
    cbnz    w0, 9f
    str     w15, [sp, #-16]!
    mov     w0, #0x21                   // boot protocol
    mov     w1, #0x0b
    mov     w2, #0
    mov     w3, w15
    mov     w4, #0
    bl      x_ctrl
    ldr     w3, [sp], #16
    mov     w0, #0x21                   // reports only when something changes
    mov     w1, #0x0a
    mov     w2, #0
    mov     w4, #0
    bl      x_ctrl

    add     x9, x21, #U_KBD             // 15 report requests and a link back to the start
    add     x10, x22, #U_BUF
    add     x10, x10, #0x100
    mov     w11, #KBD_TRBS
6:  str     x10, [x9]
    mov     w1, #8
    str     w1, [x9, #8]
    mov     w1, #(TRB_NORMAL | (1 << 5) | (1 << 2) | 1)
    str     w1, [x9, #12]
    add     x9, x9, #16
    add     x10, x10, #8
    subs    w11, w11, #1
    b.ne    6b
    add     x1, x22, #U_KBD
    str     x1, [x9]
    str     wzr, [x9, #8]
    mov     w1, #(TRB_LINK | (1 << 1) | 1)
    str     w1, [x9, #12]
    dsb     sy
    ldr     x7, [x28, #V_XDB]
    str     w26, [x7, x24, lsl #2]      // go
    USTEP   11
    mov     w0, #1
    str     w0, [x28, #V_XKBD]
    mov     w0, #0
    b       8f
9:  mov     w0, #1
8:  ldp     x25, x26, [sp, #64]
    ldp     x23, x24, [sp, #48]
    ldp     x21, x22, [sp, #32]
    ldp     x19, x20, [sp, #16]
    ldp     x29, x30, [sp], #80
    ret

// usb_hub: w0 = root port, w1 = the hub's speed, w2 = its slot. The hub has its
// address. Configures it, switches its ports on, resets each port that has a
// device and tries that device as a keyboard. Returns w0 = 0 if one was found.
usb_hub:
    stp     x29, x30, [sp, #-80]!
    stp     x19, x20, [sp, #16]
    stp     x21, x22, [sp, #32]
    stp     x23, x24, [sp, #48]
    stp     x25, x26, [sp, #64]
    mov     w19, w0
    mov     w20, w1
    mov     w24, w2
    ldr     x21, [x28, #V_XMEM]
    ldr     x22, [x28, #V_XBUS]
    mov     w0, #0x80                   // configuration descriptor, to learn the configuration's number
    mov     w1, #6
    mov     w2, #0x200
    mov     w3, #0
    mov     w4, #9
    bl      x_ctrl
    cbnz    w0, 9f
    add     x9, x21, #U_BUF
    ldrb    w2, [x9, #5]
    mov     w0, #0                      // choose it
    mov     w1, #9
    mov     w3, #0
    mov     w4, #0
    bl      x_ctrl
    cbnz    w0, 9f
    USTEP   20
    mov     w0, #0xa0                   // hub descriptor: number of ports
    mov     w1, #6
    mov     w2, #0x2900
    mov     w3, #0
    mov     w4, #8
    bl      x_ctrl
    cbnz    w0, 9f
    USTEP   21
    add     x9, x21, #U_BUF
    ldrb    w23, [x9, #2]               // ports
    ldrb    w4, [x9, #3]                // bits 5-6: how long its translator needs
    ubfx    w4, w4, #5, #2
    add     x25, x21, #U_INCTX          // tell the controller that this slot is a hub
    mov     w1, #1
    str     w1, [x25, #4]
    ldr     w2, [x28, #V_XCSZ]
    mov     x3, #1
    lsl     x3, x3, x2
    add     x3, x25, x3
    mov     w1, #((1 << 27) | (1 << 26))
    orr     w1, w1, w20, lsl #20
    str     w1, [x3]
    lsl     w1, w19, #16
    orr     w1, w1, w23, lsl #24
    str     w1, [x3, #4]
    lsl     w1, w4, #16
    str     w1, [x3, #8]
    dsb     sy
    add     x0, x22, #U_INCTX
    lsl     w1, w24, #24
    mov     w2, #TRB_CONFIG_EP
    orr     w1, w1, w2
    bl      x_cmd
    mov     w25, #1                     // power to every port
1:  mov     w0, #0x23
    mov     w1, #3
    mov     w2, #8
    mov     w3, w25
    mov     w4, #0
    bl      x_ctrl
    add     w25, w25, #1
    cmp     w25, w23
    b.ls    1b
    USTEP   22
    mov     w0, #150
    bl      delay_ms
    ldr     w26, [x28, #V_XEP0I]        // the hub's place on its control ring, while a device is tried
    mov     w25, #1
2:  cmp     w25, w23
    b.hi    9f
    bl      7f                          // port status
    tbz     w0, #0, 6f                  // nothing connected
    USTEP   23
    mov     w0, #0x23                   // reset the port
    mov     w1, #3
    mov     w2, #4
    mov     w3, w25
    mov     w4, #0
    bl      x_ctrl
    mov     w0, #60
    bl      delay_ms
    bl      7f
    str     w0, [sp, #-16]!
    mov     w0, #0x23                   // acknowledge "reset done"
    mov     w1, #1
    mov     w2, #20
    mov     w3, w25
    mov     w4, #0
    bl      x_ctrl
    ldr     w0, [sp], #16
    tbz     w0, #1, 6f                  // port not enabled
    USTEP   24
    mov     w1, #1                      // the device's speed: full, low (bit 9) or high (bit 10)
    tst     w0, #0x200
    mov     w2, #2
    csel    w1, w2, w1, ne
    tst     w0, #0x400
    mov     w2, #3
    csel    w1, w2, w1, ne
    str     w25, [x28, #V_XROUTE]
    orr     w2, w24, w25, lsl #8        // a fast hub translates for a slow device
    cmp     w20, #3
    ccmp    w1, #3, #2, eq
    csel    w2, w2, wzr, lo
    str     w2, [x28, #V_XTTS]
    ldr     w26, [x28, #V_XEP0I]
    mov     w2, #U_EP0B
    str     w2, [x28, #V_XEP0]
    LDI     w2, U_DEVCTXB
    str     w2, [x28, #V_XDCTX]
    mov     w0, w19
    bl      usb_device
    cbz     w0, 8f                      // a keyboard: it stays the current device
    mov     w2, #U_EP0                  // back to the hub
    str     w2, [x28, #V_XEP0]
    mov     w2, #U_DEVCTX
    str     w2, [x28, #V_XDCTX]
    str     w24, [x28, #V_XSLOT]
    str     w26, [x28, #V_XEP0I]
    str     wzr, [x28, #V_XROUTE]
6:  add     w25, w25, #1
    b       2b
7:  stp     x29, x30, [sp, #-16]!       // status word of port w25 -> w0 (0 if the request failed)
    mov     w0, #0xa3
    mov     w1, #0
    mov     w2, #0
    mov     w3, w25
    mov     w4, #4
    bl      x_ctrl
    mov     w1, w0
    add     x9, x21, #U_BUF
    ldrh    w0, [x9]
    cmp     w1, #0
    csel    w0, w0, wzr, eq
    ldp     x29, x30, [sp], #16
    ret
9:  mov     w0, #1
8:  ldp     x25, x26, [sp, #64]
    ldp     x23, x24, [sp, #48]
    ldp     x21, x22, [sp, #32]
    ldp     x19, x20, [sp, #16]
    ldp     x29, x30, [sp], #80
    ret

// key_push: w0 = key code (USB usage), w1 = modifier bits. Turns it into a
// character and puts it into the key buffer. Clobbers x0-x4.
key_push:
    sub     w0, w0, #4
    cmp     w0, #(0x38 - 4)
    b.hi    1f
    adr     x2, key_plain
    adr     x3, key_shift
    mov     w4, #0x22
    tst     w1, w4                      // either shift key
    csel    x2, x3, x2, ne
    ldrb    w0, [x2, x0]
    ldr     w2, [x28, #V_KHEAD]
    add     x3, x28, #V_KFIFO
    strb    w0, [x3, x2]
    add     w2, w2, #1
    and     w2, w2, #15
    str     w2, [x28, #V_KHEAD]
1:  ret
key_plain:
    .ascii  "abcdefghijklmnopqrstuvwxyz1234567890"
    .byte   13, 27, 8, 9, 32
    .ascii  "-=[]\\#;'`,./"
key_shift:
    .ascii  "ABCDEFGHIJKLMNOPQRSTUVWXYZ!@#$%^&*()"
    .byte   13, 27, 8, 9, 32
    .ascii  "_+{}|~:\"~<>?"
    .balign 4

// usb_poll: look for a keyboard report; new keys go into the key buffer. A
// key that stays down repeats after 0.4 s, then every 40 ms.
usb_poll:
    stp     x29, x30, [sp, #-64]!
    stp     x19, x20, [sp, #16]
    stp     x21, x22, [sp, #32]
    stp     x23, x24, [sp, #48]
    ldr     w0, [x28, #V_XKBD]
    cbz     w0, 9f
1:  bl      x_event
    cbnz    w0, 6f
    ubfx    w4, w3, #10, #6
    cmp     w4, #32                     // a finished transfer?
    b.ne    1b
    ubfx    w4, w3, #16, #5
    ldr     w5, [x28, #V_XDCI]
    cmp     w4, w5
    b.ne    1b
    ldr     x19, [x28, #V_XBUS]         // which of our requests it was
    add     x19, x19, #U_KBD
    sub     x19, x1, x19
    lsr     x19, x19, #4
    cmp     x19, #KBD_TRBS
    b.hs    1b
    ldr     x20, [x28, #V_XMEM]
    add     x21, x20, #U_BUF
    add     x21, x21, #0x100
    add     x21, x21, x19, lsl #3       // its report
    lsr     w0, w2, #24                 // success or short packet: use the report
    cmp     w0, #1
    mov     w1, #13
    ccmp    w0, w1, #4, ne
    b.ne    4f
    ldrb    w22, [x21]                  // modifier keys
    mov     w23, #2
2:  ldrb    w24, [x21, x23]             // every key in the new report that was not in the last one
    cmp     w24, #4
    b.lo    3f
    add     x1, x28, #V_KLAST
    mov     w2, #2
21: ldrb    w3, [x1, x2]
    cmp     w3, w24
    b.eq    3f
    add     w2, w2, #1
    cmp     w2, #8
    b.lo    21b
    mov     w0, w24
    mov     w1, w22
    bl      key_push
    str     w24, [x28, #V_KREP]         // it becomes the repeating key
    str     w22, [x28, #V_KREPM]
    mrs     x0, cntpct_el0
    ldr     x1, [x28, #V_FRQ]
    mov     x2, #400
    mul     x1, x1, x2
    mov     x2, #1000
    udiv    x1, x1, x2
    add     x0, x0, x1
    str     x0, [x28, #V_KREPT]
3:  add     w23, w23, #1
    cmp     w23, #8
    b.lo    2b
    ldr     w24, [x28, #V_KREP]         // the repeating key was released?
    cbz     w24, 33f
    mov     w2, #2
31: ldrb    w3, [x21, x2]
    cmp     w3, w24
    b.eq    33f
    add     w2, w2, #1
    cmp     w2, #8
    b.lo    31b
    str     wzr, [x28, #V_KREP]
33: ldr     x0, [x21]                   // remember this report
    str     x0, [x28, #V_KLAST]
4:  add     x1, x20, #U_KBD             // hand the request back to the controller for the next lap
    add     x1, x1, x19, lsl #4
    ldr     w2, [x1, #12]
    eor     w2, w2, #1
    str     w2, [x1, #12]
    cbnz    x19, 5f
    add     x3, x20, #U_KBD             // first request of a lap done: the link gets this lap's cycle bit
    ldr     w4, [x3, #(KBD_TRBS * 16 + 12)]
    eor     w5, w2, #1
    bfi     w4, w5, #0, #1
    str     w4, [x3, #(KBD_TRBS * 16 + 12)]
5:  dsb     sy
    ldr     x7, [x28, #V_XDB]
    ldr     w6, [x28, #V_XSLOT]
    ldr     w5, [x28, #V_XDCI]
    str     w5, [x7, x6, lsl #2]
    b       1b
6:  ldr     w24, [x28, #V_KREP]         // no more events: key repeat
    cbz     w24, 9f
    mrs     x0, cntpct_el0
    ldr     x1, [x28, #V_KREPT]
    cmp     x0, x1
    b.lo    9f
    ldr     x2, [x28, #V_FRQ]
    mov     x3, #25
    udiv    x2, x2, x3                  // 40 ms
    add     x1, x1, x2
    str     x1, [x28, #V_KREPT]
    mov     w0, w24
    ldr     w1, [x28, #V_KREPM]
    bl      key_push
9:  ldp     x23, x24, [sp, #48]
    ldp     x21, x22, [sp, #32]
    ldp     x19, x20, [sp, #16]
    ldp     x29, x30, [sp], #64
    ret

// usb_getkey: returns w0 = next character typed on the keyboard, or -1.
usb_getkey:
    stp     x29, x30, [sp, #-16]!
    bl      usb_poll
    ldr     w1, [x28, #V_KTAIL]
    ldr     w2, [x28, #V_KHEAD]
    cmp     w1, w2
    mov     w0, #-1
    b.eq    1f
    add     x3, x28, #V_KFIFO
    ldrb    w0, [x3, x1]
    add     w1, w1, #1
    and     w1, w1, #15
    str     w1, [x28, #V_KTAIL]
1:  ldp     x29, x30, [sp], #16
    ret
