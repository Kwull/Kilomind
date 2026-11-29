// probe.S - first image for the Raspberry Pi 5: boots without an operating
// system, shows a hardware report on HDMI and on the debug UART, and measures
// what the later design depends on (SD read speed, memory read speed, whether
// RP1 is reachable, how the fan behaves).
//
// It only reads from the SD card and from device registers, except for:
// the fan pin (RP1 GPIO45), the CPU clock request to the firmware, and one
// test word per GB of RAM.

    .arch   armv8.2-a+crc

.equ SMALL_TEXT_ON_LOW_SCREENS, 1

    .include "defs.inc"
.ifndef FB_DEPTH
.equ FB_DEPTH, 16                       // colour depth asked for; the firmware's answer decides
.endif
    .include "boot.inc"
    .include "io.inc"
    .include "con.inc"
    .include "smp.inc"
    .include "sd.inc"

// ---------------------------------------------------------------- start-up

wrong_el:
    mov     w0, #0
    bl      uart_init
    adr     x0, s_wrong_el
    bl      puts
    b       halt

main:
    adr     x3, 1f                      // if touching the UART faults, go on without it
    str     x3, [x28, #V_FAULT_PC]
    mov     x3, sp
    str     x3, [x28, #V_FAULT_SP]
.ifdef PI4
    LDI     x9, 0xFE200000              // green LED (GPIO42) on: the program has started
    ldr     w0, [x9, #0x10]
    bic     w0, w0, #0x1c0
    orr     w0, w0, #0x40
    str     w0, [x9, #0x10]
    mov     w0, #1
    bl      led_set
.endif
    mov     w0, #0                      // UART with the firmware's settings, so that there is
    bl      uart_init                   // output even if the first firmware request goes wrong
    adr     x0, s_hello
    bl      puts
1:  str     xzr, [x28, #V_FAULT_PC]
    adr     x0, tpl_info                // one firmware request with everything we need early
    adr     x1, mboxbuf
    bl      mbox_send
    str     w0, [x28, #V_MBERR]
    adr     x19, mboxbuf
    ldr     x0, [x28, #V_UART]
    cbz     x0, 1f
    ldr     w0, [x19, #I_UARTCLK]       // now with the exact divisor for 115200 baud
    bl      uart_init
1:

    ldr     w0, [x19, #I_REV]           // RAM size is coded in the board revision
    ubfx    w1, w0, #20, #3
    subs    w1, w1, #2
    csel    w1, wzr, w1, lo
    mov     w2, #1
    lsl     w2, w2, w1
    ldr     w3, [x28, #V_MBERR]
    cmp     w3, #0
    mov     w4, #4                      // no answer from the firmware: assume 4 GB
    csel    w2, w2, w4, eq
    cmp     w2, #16
    mov     w4, #16
    csel    w2, w2, w4, ls
    str     w2, [x28, #V_RAMGB]

    ldr     w0, [x19, #I_DISPW]         // screen: take the size the firmware reports
    ldr     w1, [x19, #I_DISPH]
    sub     w2, w0, #640
    cmp     w2, #(4096 - 640)
    b.hi    1f
    sub     w2, w1, #480
    cmp     w2, #(2160 - 480)
    b.ls    2f
1:  mov     w0, #1280
    mov     w1, #720
2:
.ifdef FORCE_W
    LDI     w0, FORCE_W
    LDI     w1, FORCE_H
.endif
20: adr     x2, tpl_fb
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
    b.ne    3f                          // neither 16 nor 32 bits: no screen
    str     x0, [x28, #V_FBPA]
    str     w1, [x28, #V_PITCH]
    ldr     w0, [x2, #F_W]
    ldr     w1, [x2, #F_H]
    str     w0, [x28, #V_W]
    str     w1, [x28, #V_H]
3:
.ifdef PI4
    ldr     x0, [x28, #V_FBPA]          // no screen: once more with 32 bits per pixel and 1280 x 720
    cbnz    x0, 31f
    adr     x2, tpl_fb
    ldr     w0, [x2, #F_DEPTH]
    cmp     w0, #32
    b.eq    31f
    mov     w0, #32
    str     w0, [x2, #F_DEPTH]
    mov     w0, #1280
    mov     w1, #720
    b       20b
31: bl      led_code
.endif
    adr     x0, s_early
    ldr     w1, [x28, #V_MBERR]
    ldr     x2, [x28, #V_FBPA]
    ldr     w3, [x28, #V_BPP]
    bl      kprintf

    bl      pgt_build
    bl      mmu_on
    LDI     x0, NC_ALIAS
    str     x0, [x28, #V_NCOFF]
    bl      con_init

    str     wzr, [x28, #V_STAGE]        // run the stages; a fault in one skips to the next
1:  ldr     w0, [x28, #V_STAGE]
    adr     x1, stage_tab
    ldr     w2, [x1, x0, lsl #2]
    cbz     w2, halt
    add     x2, x1, w2, sxtw
    adr     x3, 2f
    str     x3, [x28, #V_FAULT_PC]
    mov     x3, sp
    str     x3, [x28, #V_FAULT_SP]
    blr     x2
2:  str     xzr, [x28, #V_FAULT_PC]
    ldr     w0, [x28, #V_STAGE]
    add     w0, w0, #1
    str     w0, [x28, #V_STAGE]
    b       1b

stage_tab:
    .word   st_frame - stage_tab
    .word   st_sys - stage_tab
    .word   st_clock - stage_tab
.ifdef TESTS
    .word   st_t_fault - stage_tab
    .word   st_t_scroll - stage_tab
.endif
.ifdef PI4
    .word   st_pi4 - stage_tab
    .word   st_pi4pcie - stage_tab
.endif
.ifndef QEMU
    .word   st_pcie - stage_tab
    .word   st_rp1 - stage_tab
    .word   st_usb - stage_tab
    .word   st_fan - stage_tab
.endif
    .word   st_sd - stage_tab
    .word   st_smp - stage_tab
    .word   st_mem - stage_tab
    .word   st_loop - stage_tab
    .word   0

// ---------------------------------------------------------------- stages

// System facts collected by the first firmware request.
st_sys:
    stp     x29, x30, [sp, #-32]!
    str     x19, [sp, #16]
    adr     x19, mboxbuf
    ldr     x0, [x28, #V_NCOFF]
    add     x19, x19, x0
    adr     x0, s_sys1
    adr     x1, s_variant
    ldr     w2, [x28, #V_EL]
    ldr     x3, [x28, #V_DTB]
    mrs     x4, midr_el1
    bl      kprintf
    adr     x0, s_sys2
    ldr     w1, [x19, #I_FW]
    ldr     w2, [x19, #I_REV]
    ldr     w3, [x28, #V_RAMGB]
    ldr     x4, [x28, #V_FRQ]
    ldr     w5, [x28, #V_MBERR]
    bl      kprintf
    adr     x0, s_sys3
    ldr     w1, [x19, #I_ARMCLK]
    ldr     w2, [x19, #I_ARMMIN]
    ldr     w3, [x19, #I_ARMMAX]
    ldr     w4, [x19, #I_UARTCLK]
    ldr     w5, [x19, #I_EMMCCLK]
    bl      kprintf
    adr     x0, s_sys4
    ldr     w1, [x19, #I_TEMP]
    ldr     w2, [x19, #I_TEMPMAX]
    bl      kprintf
    adr     x0, s_sys5
    ldr     w1, [x28, #V_W]
    ldr     w2, [x28, #V_H]
    ldr     w3, [x28, #V_BPP]
    ldr     w4, [x28, #V_PITCH]
    ldr     x5, [x28, #V_FBPA]
    ldr     w6, [x28, #V_COLS]
    ldr     w7, [x28, #V_ROWS]
    bl      kprintf
    ldr     x19, [sp, #16]
    ldp     x29, x30, [sp], #32
    ret

// measure_mhz: time a loop that takes one clock cycle per turn. Returns x0 = MHz.
measure_mhz:
    LDI     x0, CAL_LOOPS_M*1000000
    mrs     x1, cntpct_el0
1:  subs    x0, x0, #1
    b.ne    1b
    mrs     x2, cntpct_el0
    sub     x2, x2, x1
    ldr     x3, [x28, #V_FRQ]
    mov     x4, #CAL_LOOPS_M
    mul     x3, x3, x4
    udiv    x0, x3, x2
    ret

// Real CPU speed; ask the firmware for the maximum if it runs slower.
.ifdef PI4
// The green LED tells how far the program got when the screen stays dark:
// steady on = started; then groups of blinks: 1 = no answer from the firmware,
// 2 = firmware answers but gave no screen, 3 = the screen was set up.
led_set:
    LDI     x9, 0xFE200000
    mov     w1, #0x400
    cbz     w0, 1f
    str     w1, [x9, #0x20]
    ret
1:  str     w1, [x9, #0x2c]
    ret
led_code:
    stp     x29, x30, [sp, #-32]!
    stp     x19, x20, [sp, #16]
    mov     w19, #1
    ldr     w0, [x28, #V_MBERR]
    cbnz    w0, 1f
    add     w19, w19, #1
    ldr     x0, [x28, #V_FBPA]
    cbz     x0, 1f
    add     w19, w19, #1
1:  mov     w0, #0
    bl      led_set
    mov     w0, #600
    bl      delay_ms
2:  mov     w0, #1
    bl      led_set
    mov     w0, #200
    bl      delay_ms
    mov     w0, #0
    bl      led_set
    mov     w0, #300
    bl      delay_ms
    subs    w19, w19, #1
    b.ne    2b
    mov     w0, #600
    bl      delay_ms
    ldp     x19, x20, [sp, #16]
    ldp     x29, x30, [sp], #32
    ret

// Pi 4: what the engine port needs to know about the CPU. A fault in the second
// stage (the PCIe block may be held in reset) only loses that line.
st_pi4:
    stp     x29, x30, [sp, #-16]!
    mrs     x1, id_aa64isar0_el1
    mrs     x2, id_aa64pfr0_el1
    mrs     x3, id_aa64mmfr0_el1
    adr     x0, s_pi4a
    bl      kprintf
    ldp     x29, x30, [sp], #16
    ret
st_pi4pcie:
    stp     x29, x30, [sp, #-16]!
    LDI     x9, PCIE4_BASE
    add     x10, x9, #0x4000
    ldr     w1, [x10, #0x68]            // link status: bit 7 = link up, bit 5 = data link active
    ldr     w2, [x10, #0x6c]            // revision of the block
    ldr     w3, [x9]                    // vendor and device number of the bridge
    add     x10, x9, #0x9000
    ldr     w4, [x10, #0x210]           // reset control
    adr     x0, s_pi4b
    bl      kprintf
    ldp     x29, x30, [sp], #16
    ret
.endif

// A thin frame around the part of the screen the program uses. If all four
// sides of it can be seen, nothing is hidden behind the bezel.
st_frame:
    stp     x29, x30, [sp, #-48]!
    stp     x19, x20, [sp, #16]
    stp     x21, x22, [sp, #32]
    ldr     w21, [x28, #V_W]
    ldr     w22, [x28, #V_H]
    mov     w19, #0
1:  mov     w0, w19                     // top and bottom
    mov     w1, #0
    bl      9f
    mov     w0, w19
    sub     w1, w22, #1
    bl      9f
    add     w19, w19, #1
    cmp     w19, w21
    b.lo    1b
    mov     w19, #0
2:  mov     w0, #0                      // left and right
    mov     w1, w19
    bl      9f
    sub     w0, w21, #1
    mov     w1, w19
    bl      9f
    add     w19, w19, #1
    cmp     w19, w22
    b.lo    2b
    ldp     x21, x22, [sp, #32]
    ldp     x19, x20, [sp, #16]
    ldp     x29, x30, [sp], #48
    ret
9:  ldr     x9, [x28, #V_FB]            // one pixel at (w0, w1), all bits set
    cbz     x9, 8f
    ldr     w10, [x28, #V_PITCH]
    ldr     w11, [x28, #V_BPP]
    umaddl  x9, w1, w10, x9
    umaddl  x9, w0, w11, x9
    mov     w2, #-1
    tbnz    w11, #1, 7f
    str     w2, [x9]
8:  ret
7:  strh    w2, [x9]
    ret

st_clock:
    stp     x29, x30, [sp, #-32]!
    str     x19, [sp, #16]
    bl      measure_mhz
    mov     x1, x0
    adr     x0, s_clk1
    bl      kprintf
    adr     x19, mboxbuf
    ldr     x0, [x28, #V_NCOFF]
    add     x19, x19, x0
    ldr     w1, [x19, #I_ARMCLK]
    ldr     w2, [x19, #I_ARMMAX]
    cmp     w1, w2
    b.hs    1f
    adr     x0, tpl_setclk
    str     w2, [x0, #C_RATE]
    adr     x1, mboxbuf2
    bl      mbox_send
    mov     w19, w0
    bl      measure_mhz
    mov     x1, x0
    mov     w2, w19
    adr     x0, s_clk2
    bl      kprintf
1:  ldr     x19, [sp, #16]
    ldp     x29, x30, [sp], #32
    ret

.ifndef QEMU

// Registers of the PCIe root complex that RP1 hangs on: link state and the
// address windows the firmware set up.
st_pcie:
    stp     x29, x30, [sp, #-48]!
    stp     x19, x20, [sp, #16]
    str     x21, [sp, #32]
    LDI     x19, PCIE_BASE
    adr     x20, pcie_regs
    mov     w21, #0
1:  ldrh    w0, [x20], #2
    cbz     w0, 3f
    ldr     w1, [x19, x0]
    tst     w21, #7
    adr     x0, s_h8
    adr     x2, s_pcie
    csel    x0, x2, x0, eq              // every 8 values start a new line with a label
    bl      kprintf
    add     w21, w21, #1
    tst     w21, #7
    b.ne    1b
    mov     w0, #10
    bl      putc
    b       1b
3:  ldr     x21, [sp, #32]
    ldp     x19, x20, [sp, #16]
    ldp     x29, x30, [sp], #48
    ret

pcie_regs:
    .hword  0x4008, 0x400c, 0x4010, 0x402c, 0x4030, 0x4034, 0x4038, 0x403c
    .hword  0x4068, 0x4070, 0x4080, 0x4084, 0x40ac, 0x40b0, 0x40b4, 0x40b8
    .hword  0
    .balign 4

// Is RP1 reachable without setting up PCIe ourselves?
st_rp1:
    stp     x29, x30, [sp, #-16]!
    LDI     x9, RP1_BASE
    ldr     w1, [x9]
    ldr     w2, [x9, #4]
    LDI     w4, 0x20001927
    cmp     w1, w4
    cset    w3, eq
    str     w3, [x28, #V_RP1OK]
    mrs     x4, isr_el1
    adr     x0, s_rp1
    bl      kprintf
    ldp     x29, x30, [sp], #16
    ret

// USB controllers inside RP1: version and what is plugged into each port.
st_usb:
    stp     x29, x30, [sp, #-48]!
    stp     x19, x20, [sp, #16]
    stp     x21, x22, [sp, #32]
    ldr     w0, [x28, #V_RP1OK]
    cbz     w0, 9f
    mov     w22, #0
1:  LDI     x19, XHCI0_BASE
    add     x19, x19, x22, lsl #20      // second controller is 1 MB further
    ldr     w2, [x19]                   // capability length and version
    ldr     w3, [x19, #4]               // structural parameters 1: port count on top
    and     w4, w2, #0xff
    add     x20, x19, x4                // operational registers
    ldr     w4, [x20]
    ldr     w5, [x20, #4]
    lsr     w21, w3, #24
    cmp     w21, #5
    mov     w6, #5
    csel    w21, w21, w6, ls
    mov     w1, w22
    adr     x0, s_usb
    bl      kprintf
    add     x20, x20, #0x400            // port status registers
    cbz     w21, 3f
2:  ldr     w1, [x20], #16
    adr     x0, s_h8
    bl      kprintf
    subs    w21, w21, #1
    b.ne    2b
3:  mov     w0, #10
    bl      putc
    add     w22, w22, #1
    cmp     w22, #2
    b.lo    1b
9:  ldp     x21, x22, [sp, #32]
    ldp     x19, x20, [sp, #16]
    ldp     x29, x30, [sp], #48
    ret

// Fan pin (GPIO45) as the firmware left it.
st_fan:
    stp     x29, x30, [sp, #-16]!
    ldr     w0, [x28, #V_RP1OK]
    cbz     w0, 9f
    LDI     x9, RP1_GPIO2_IO
    ldr     w1, [x9, #(FAN_BIT * 8 + 4)]
    ldr     w2, [x9, #(FAN_BIT * 8)]
    LDI     x9, RP1_GPIO2_PAD
    ldr     w3, [x9, #(FAN_BIT * 4 + 4)]
    LDI     x9, RP1_GPIO2_RIO
    ldr     w4, [x9]
    ldr     w5, [x9, #4]
    ldr     w6, [x9, #8]
    adr     x0, s_fan
    bl      kprintf
9:  ldp     x29, x30, [sp], #16
    ret

// fan_set: w0 = 1 drives the fan pin low, 2 drives it high. Clobbers x1-x5, x9.
fan_set:
    LDI     x9, RP1_GPIO2_RIO
    mov     w1, #(1 << FAN_BIT)
    mov     x2, #0x3000                 // "clear bits" view of the registers
    mov     x3, #0x2000                 // "set bits" view
    cmp     w0, #2
    csel    x2, x3, x2, eq
    str     w1, [x9, x2]                // output level
    add     x4, x9, #0x2000
    str     w1, [x4, #4]                // output enable
    LDI     x9, RP1_GPIO2_PAD
    ldr     w5, [x9, #(FAN_BIT * 4 + 4)]
    bic     w5, w5, #0x80               // output not disabled
    bic     w5, w5, #0x0c               // no pull-up, no pull-down
    orr     w5, w5, #0x40               // input enabled
    str     w5, [x9, #(FAN_BIT * 4 + 4)]
    LDI     x9, RP1_GPIO2_IO
    ldr     w5, [x9, #(FAN_BIT * 8 + 4)]
    bic     w5, w5, #0x1f               // function select
    bic     w5, w5, #0x3f000            // no output, enable or input overrides
    add     w5, w5, #5                  // function 5: plain GPIO
    str     w5, [x9, #(FAN_BIT * 8 + 4)]
    ret

.endif

    .include "sdprobe.inc"

// Start cores 1..3.
st_smp:
    stp     x29, x30, [sp, #-16]!
    bl      smp_start
    add     x9, x28, #V_UP
    ldrb    w1, [x9, #1]
    ldrb    w2, [x9, #2]
    ldrb    w3, [x9, #3]
    add     x9, x28, #V_PSCI
    ldr     w4, [x9, #4]
    ldr     w5, [x9, #8]
    ldr     w6, [x9, #12]
    adr     x0, s_smp
    bl      kprintf
    ldp     x29, x30, [sp], #16
    ret

// job_memread: w0 = core. Reads this core's slice of RAM, 64 bytes per turn.
job_memread:
    ldr     w1, [x28, #V_BN]
    cmp     w0, w1
    b.hs    9f
    ldr     x2, [x28, #V_BBASE]
    ldr     x3, [x28, #V_BSTRIDE]
    mov     w0, w0
    madd    x2, x3, x0, x2
    ldr     x4, [x28, #V_BSIZE]
    ldr     w5, [x28, #V_BPASS]
1:  mov     x6, x2
    add     x7, x2, x4
2:  ldp     q0, q1, [x6]
    ldp     q2, q3, [x6, #32]
    add     x6, x6, #64
    cmp     x6, x7
    b.lo    2b
    subs    w5, w5, #1
    b.ne    1b
9:  ret

// bench: w0 = number of cores, x1 = distance between the cores' slices.
// Returns x0 = MB per second for all cores together.
bench:
    stp     x29, x30, [sp, #-32]!
    stp     x19, x20, [sp, #16]
    mov     w19, w0
    str     w0, [x28, #V_BN]
    str     x1, [x28, #V_BSTRIDE]
    LDI     x2, BENCH_BASE
    str     x2, [x28, #V_BBASE]
    LDI     x2, BENCH_SIZE
    str     x2, [x28, #V_BSIZE]
    mov     w2, #BENCH_PASSES
    str     w2, [x28, #V_BPASS]
    mrs     x20, cntpct_el0
    adr     x0, job_memread
    bl      run_job
    mrs     x1, cntpct_el0
    sub     x1, x1, x20
    LDI     x2, (BENCH_SIZE>>20)*BENCH_PASSES
    mul     x2, x2, x19
    ldr     x3, [x28, #V_FRQ]
    mul     x2, x2, x3
    udiv    x0, x2, x1
    ldp     x19, x20, [sp, #16]
    ldp     x29, x30, [sp], #32
    ret

// RAM check (one word per GB) and memory read speed.
st_mem:
    stp     x29, x30, [sp, #-48]!
    stp     x19, x20, [sp, #16]
    stp     x21, x22, [sp, #32]
    ldr     w2, [x28, #V_RAMGB]         // write a different word 1 MB into every GB above the first
    mov     x3, #1
    LDI     x6, 0x5a5a5a5aa5a5a5a5
    b       2f
1:  lsl     x4, x3, #30
    add     x4, x4, #0x100000
    eor     x5, x4, x6
    str     x5, [x4]
    add     x3, x3, #1
2:  cmp     x3, x2
    b.lo    1b
    mov     x3, #1                      // then read them all back
    mov     w7, #0
    b       4f
3:  lsl     x4, x3, #30
    add     x4, x4, #0x100000
    eor     x5, x4, x6
    ldr     x8, [x4]
    cmp     x8, x5
    cinc    w7, w7, eq
    add     x3, x3, #1
4:  cmp     x3, x2
    b.lo    3b
    mov     w1, w7
    sub     w2, w2, #1
    adr     x0, s_mem1
    bl      kprintf
    mov     w0, #1
    LDI     x1, BENCH_SIZE
    bl      bench
    mov     x19, x0
    mov     w0, #2
    LDI     x1, BENCH_SIZE
    bl      bench
    mov     x20, x0
    mov     w0, #4
    LDI     x1, BENCH_SIZE
    bl      bench
    mov     x21, x0
    mov     w0, #4                      // slices a quarter of the RAM apart
    ldr     w1, [x28, #V_RAMGB]
    lsl     x1, x1, #28
    bl      bench
    mov     x4, x0
    mov     x1, x19
    mov     x2, x20
    mov     x3, x21
    adr     x0, s_mem2
    bl      kprintf
    ldp     x21, x22, [sp, #32]
    ldp     x19, x20, [sp, #16]
    ldp     x29, x30, [sp], #48
    ret

// Runs for ever: full load on all cores, one status line that is rewritten
// in place, and the fan pin test (first 45 seconds).
st_loop:
    adr     x0, s_loop0
    bl      puts
    mrs     x20, cntpct_el0
1:
.ifdef PI4
    bl      led_code
.endif
    mrs     x0, cntpct_el0
    sub     x0, x0, x20
    ldr     x1, [x28, #V_FRQ]
    udiv    x21, x0, x1                 // seconds in this stage
    adr     x22, s_fan_na
.ifndef QEMU
    ldr     w0, [x28, #V_RP1OK]
    cbz     w0, 3f
    mov     w0, #0                      // 0-14 s: pin untouched
    adr     x22, s_fan_0
    cmp     x21, #15
    b.lo    2f
    mov     w0, #2                      // 30-44 s: pin high
    adr     x22, s_fan_hi
    sub     x1, x21, #30
    cmp     x1, #15
    b.lo    2f
    mov     w0, #1                      // 15-29 s and from 45 s on: pin low
    adr     x22, s_fan_lo
2:  ldr     w1, [x28, #V_FANMODE]
    cmp     w0, w1
    b.eq    3f
    str     w0, [x28, #V_FANMODE]
    bl      fan_set
3:
.endif
    mov     x23, #0
    cmp     x21, #60                    // full load for the first minute only
    b.hs    4f
    mov     w0, #4
    LDI     x1, BENCH_SIZE
    bl      bench
    mov     x23, x0
    b       5f
4:  mov     w0, #1000
    bl      delay_ms
5:  adr     x0, tpl_stat
    adr     x1, mboxbuf2
    bl      mbox_send
    adr     x9, mboxbuf2
    ldr     x0, [x28, #V_NCOFF]
    add     x9, x9, x0
    mov     x1, x21
    ldr     w2, [x9, #S_TEMP]
    ldr     w3, [x9, #S_CLK]
    LDI     w4, 1000000
    udiv    w3, w3, w4
    ldr     w4, [x9, #S_THR]
    mov     x5, x23
    mov     x6, x22
    adr     x0, s_loop
    bl      kprintf
.ifdef PI4
    b       1b
.else
.ifdef QEMU
    cmp     x21, #2                     // the emulator test ends after a few lines
    b.lo    1b
    adr     x0, s_done
    bl      puts
    b       halt
.else
    b       1b
.endif
.endif

.ifdef TESTS
// Test builds only: a deliberate fault (the next stage must still run) and
// enough lines to make the screen scroll.
st_t_fault:
    stp     x29, x30, [sp, #-16]!
    adr     x0, s_t_fault1
    bl      puts
    LDI     x1, 0x7f00000000            // nothing is mapped here
    ldr     w0, [x1]
    adr     x0, s_t_fault2
    bl      puts
    ldp     x29, x30, [sp], #16
    ret

st_t_scroll:
    stp     x29, x30, [sp, #-32]!
    str     x19, [sp, #16]
    mov     w19, #0
1:  mov     w1, w19
    adr     x0, s_t_scroll
    bl      kprintf
    add     w19, w19, #1
    cmp     w19, #70
    b.lo    1b
    ldr     x19, [sp, #16]
    ldp     x29, x30, [sp], #32
    ret
s_t_fault1: .asciz "test: reading an unmapped address\n"
s_t_fault2: .asciz "test: FAULT WAS NOT TAKEN\n"
s_t_scroll: .asciz "test: scroll line %d\n"
    .balign 4
.endif

// ---------------------------------------------------------------- firmware requests

tpl_info:
    .word   tpl_info_end - tpl_info, 0
    PTAG    0x00000001, 4, 0            // firmware revision
i_fw:       .word 0
    PTAG    0x00010002, 4, 0            // board revision
i_rev:      .word 0
    PTAG    0x00030002, 8, 4            // clock rate: UART
            .word 2
i_uartclk:  .word 0
    PTAG    0x00030002, 8, 4            // clock rate: CPU
            .word 3
i_armclk:   .word 0
    PTAG    0x00030004, 8, 4            // highest CPU clock rate
            .word 3
i_armmax:   .word 0
    PTAG    0x00030007, 8, 4            // lowest CPU clock rate
            .word 3
i_armmin:   .word 0
    PTAG    0x00030002, 8, 4            // clock rate: SD controller
            .word 1
i_emmcclk:  .word 0
    PTAG    0x00030006, 8, 4            // temperature, 1/1000 degree
            .word 0
i_temp:     .word 0
    PTAG    0x0003000a, 8, 4            // temperature at which the firmware throttles
            .word 0
i_tempmax:  .word 0
    PTAG    0x00040003, 8, 0            // size of the display
i_dispw:    .word 0
i_disph:    .word 0
    .word   0
tpl_info_end:
.equ I_FW,      i_fw - tpl_info
.equ I_REV,     i_rev - tpl_info
.equ I_UARTCLK, i_uartclk - tpl_info
.equ I_ARMCLK,  i_armclk - tpl_info
.equ I_ARMMAX,  i_armmax - tpl_info
.equ I_ARMMIN,  i_armmin - tpl_info
.equ I_EMMCCLK, i_emmcclk - tpl_info
.equ I_TEMP,    i_temp - tpl_info
.equ I_TEMPMAX, i_tempmax - tpl_info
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
    PTAG    0x00048005, 4, 4            // bits per pixel: 16 is what the Pi 5 firmware gives by default
f_depth:    .word FB_DEPTH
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

tpl_stat:
    .word   tpl_stat_end - tpl_stat, 0
    PTAG    0x00030006, 8, 4            // temperature
            .word 0
s_temp:     .word 0
    PTAG    0x00030002, 8, 4            // CPU clock rate
            .word 3
s_clk:      .word 0
    PTAG    0x00030046, 4, 4            // under-voltage and throttling flags
s_thr:      .word 0xffff
    .word   0
tpl_stat_end:
.equ S_TEMP,    s_temp - tpl_stat
.equ S_CLK,     s_clk - tpl_stat
.equ S_THR,     s_thr - tpl_stat

tpl_setclk:
    .word   tpl_setclk_end - tpl_setclk, 0
    PTAG    0x00038002, 12, 12          // set clock rate: CPU
            .word 3
c_rate:     .word 0
            .word 0
    .word   0
tpl_setclk_end:
.equ C_RATE,    c_rate - tpl_setclk

// ---------------------------------------------------------------- text

s_variant:
.ifdef PI4
    .asciz  "Pi 4"
.else
.ifdef QEMU
    .asciz  "emulator"
.else
.ifdef GZ
    .asciz  "gzip image"
.else
    .asciz  "plain image"
.endif
.endif
.endif
s_wrong_el: .asciz "\r\nE01: not started at EL2, cannot continue\r\n"
s_hello:    .asciz "\n\nkilomind probe starting\n"
s_early:    .asciz "firmware answer %d, framebuffer at %X (%d bytes/pixel), turning the MMU on\n"
s_sys1:     .asciz "kilomind probe 1 (%s)  EL%d  dtb %X  cpu id %x\n"
s_sys2:     .asciz "firmware %x  board %x  RAM %d GB  timer %d Hz  mailbox %d\n"
s_sys3:     .asciz "clocks: cpu %d (min %d, max %d)  uart %d  sd %d Hz\n"
s_sys4:     .asciz "temperature %t C (firmware limit %t C)\n"
s_sys5:     .asciz "screen %dx%d inside the margins  %d bytes/pixel  pitch %d  at %X  text %dx%d\n"
.ifdef PI4
s_pi4a:     .asciz "cpu features: isar0 %X  pfr0 %X  mmfr0 %X\n"
s_pi4b:     .asciz "pcie (usb chip): status %x  rev %x  bridge id %x  reset %x\n"
.endif
s_clk1:     .asciz "cpu speed measured: %d MHz\n"
s_clk2:     .asciz "asked firmware for max clock: now %d MHz measured (answer %d)\n"
.ifndef QEMU
s_pcie:     .asciz "pcie %x "
s_rp1:      .asciz "RP1 id %x  platform %x  reachable %d  pending %x\n"
s_usb:      .asciz "usb%d cap %x hcs %x cmd %x sts %x ports "
s_fan:      .asciz "fan pin: ctrl %x status %x pad %x  out %x oe %x in %x\n"
s_fan_0:    .asciz "untouched"
s_fan_lo:   .asciz "LOW      "
s_fan_hi:   .asciz "HIGH     "
.endif
s_h8:       .asciz "%x "
s_smp:      .asciz "cores 1-3 running: %d %d %d  (start results %x %x %x)\n"
s_mem1:     .asciz "RAM check: %d of %d test words ok\n"
s_mem2:     .asciz "memory read MB/s: 1 core %d, 2 cores %d, 4 cores %d, 4 cores spread %d\n"
s_loop0:    .asciz "all cores at full load for 60 seconds; watch the fan during the first 45\n"
s_loop:     .asciz "\r%d s  %t C  cpu %d MHz  flags %x  memory %d MB/s  fan pin %s  "
s_fan_na:   .asciz "n/a"
s_done:     .asciz "\nprobe done\n"
    .balign 4

font:
    .include "font.inc"

// ---------------------------------------------------------------- zeroed RAM after the image

    .balign 4096, 0
_image_end:
.equ bss_start,  _image_end
.equ pgtable,    bss_start              // 4 KB: level-1 translation table
.equ mboxbuf,    pgtable + 0x1000       // firmware request 1 (kept: system facts)
.equ mboxbuf2,   mboxbuf + 0x1000       // firmware request buffer for everything else
.equ vars,       mboxbuf2 + 0x1000
.equ textbuf,    vars + 0x1000          // 32 KB: one byte per text cell
.equ adma_tbl,   textbuf + 0x8000       // 16 KB: SD transfer descriptors
.equ stacks,     adma_tbl + 0x4000
.equ stack0_top, stacks + STACK_SIZE
.equ bss_end,    stacks + 4 * STACK_SIZE
