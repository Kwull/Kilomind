// boot.inc - entry point, CPU setup, page tables, exception vector.
//
// The firmware starts us at EL2 with the MMU and caches off and a pointer to
// the device tree in x0. All code is position independent (adr only), so the
// load address only has to be 2 KB aligned.

.macro LDI reg, val                     // load a constant without a literal pool
    movz    \reg, #((\val) & 0xffff)
    .if (((\val) >> 16) & 0xffff)
    movk    \reg, #(((\val) >> 16) & 0xffff), lsl #16
    .endif
    .if (((\val) >> 32) & 0xffff)
    movk    \reg, #(((\val) >> 32) & 0xffff), lsl #32
    .endif
    .if (((\val) >> 48) & 0xffff)
    movk    \reg, #(((\val) >> 48) & 0xffff), lsl #48
    .endif
.endm

    .text
    .globl  _start
_start:
    msr     daifset, #0xf               // no interrupts, ever: everything is polled
    msr     spsel, #1                   // use this level's own stack pointer
    mov     x20, x0                     // device tree pointer
    adr     x28, vars
    adr     x1, stack0_top
    mov     sp, x1
    adr     x1, bss_start
    adr     x2, bss_end
1:  stp     xzr, xzr, [x1], #16
    cmp     x1, x2
    b.lo    1b
    mrs     x0, cntfrq_el0
    str     x0, [x28, #V_FRQ]
.ifndef LEAN
    str     x20, [x28, #V_DTB]
    mrs     x0, cntpct_el0
    str     x0, [x28, #V_T0]
    mrs     x0, CurrentEL
    lsr     w0, w0, #2
    str     w0, [x28, #V_EL]
    cmp     w0, #2
    b.ne    wrong_el
.endif
    bl      cpu_init
    b       main

// cpu_init: per-core EL2 setup. Runs with the MMU off. Clobbers x0.
cpu_init:
    mov     x0, #0x80000000             // HCR_EL2: lower levels are AArch64, nothing trapped
    msr     hcr_el2, x0
    mov     x0, #0x33ff                 // CPTR_EL2: FP/SIMD not trapped
    msr     cptr_el2, x0
    msr     hstr_el2, xzr
    adr     x0, _start                  // vector base; the only slot we use is +0x200
    msr     vbar_el2, x0
    isb
    ret

// mmu_on: turn on the MMU and both caches with the table built by pgt_build.
// The mapping is 1:1, so execution just continues. Clobbers x0.
mmu_on:
    LDI     x0, 0x4404ff                // MAIR: 0 = normal cached, 1 = device, 2 = normal uncached
    msr     mair_el2, x0
    LDI     x0, 0x80823519              // TCR: 39-bit VA, 4 KB pages, 40-bit PA, cached table walks
    msr     tcr_el2, x0
    adr     x0, pgtable
    msr     ttbr0_el2, x0
    isb
    tlbi    alle2
    ic      iallu
    dsb     nsh
    isb
    LDI     x0, 0x30c51835              // SCTLR: MMU, D-cache and I-cache on
    msr     sctlr_el2, x0
    isb
    ret

// pgt_build: one level-1 table of 1 GB blocks.
//   entries b..b+n-1      RAM, cached (b = first GB of RAM, n = its size in GB)
//   the same + 256        the same RAM again, uncached (framebuffer, firmware mailbox, DMA)
//   entries in dev_blocks device registers
// Runs before the caches are on, so the table is in RAM for the other cores.
pgt_build:
    adr     x1, pgtable
    ldr     w2, [x28, #V_RAMGB]
    mov     x3, #RAM_BASE_GB
    add     x2, x2, x3
    LDI     x6, 0x0040000000000749      // uncached, never executable
1:  lsl     x4, x3, #30
    add     x5, x4, #0x741              // block, cached, read/write, inner shareable, accessed
    str     x5, [x1, x3, lsl #3]
    add     x5, x4, x6
    add     x7, x3, #256
    str     x5, [x1, x7, lsl #3]
    add     x3, x3, #1
    cmp     x3, x2
    b.lo    1b
.ifdef PI4
    b       pgt_model                   // the model view; that code is behind the vector slot
pgt_back:
.endif
    adr     x7, dev_blocks
    LDI     x6, 0x0040000000000445      // device memory, never executable
2:  ldrb    w3, [x7], #1
    cmp     w3, #0xff
    b.eq    3f
    lsl     x4, x3, #30
    add     x5, x4, x6
    str     x5, [x1, x3, lsl #3]
    b       2b
3:  ret

dev_blocks:                             // GB numbers of the device blocks, 0xff ends the list
.ifdef VIRT
    .byte   0, 0xff                     // everything below 1 GB
.else
.ifdef PI4
    .byte   3, 24, 0xff                 // 0xC0000000..0xFFFFFFFF, and the USB chip's registers at 0x6_0000_0000
.else
.ifdef QEMU
    .byte   3, 0xff                     // 0xC0000000..0xFFFFFFFF
.else
    .byte   64, 65, 124, 0xff           // 0x10_0000_0000 (PCIe, SD), 0x10_4000_0000 (SoC), 0x1F_0000_0000 (RP1)
.endif
.endif
.endif
    .balign 4

halt:
    wfe
    b       halt

// Small routines that are always needed, placed here so that the space up to
// the exception vector slot is not wasted.

// ---------------------------------------------------------------- UART (PL011)


.ifdef NOUART
// Release build: no debug UART. Text goes to the screen only and the keyboard is the only input.
uart_init:
uart_putc:
    ret
.else
// uart_init: w0 = UART clock in Hz (0 = keep the divisor the firmware set).
// 115200 baud, 8N1. Clobbers x1-x4.
uart_init:
    LDI     x1, UART_BASE
    str     x1, [x28, #V_UART]
    cbz     w0, 1f
    mov     w2, #0x200000               // let bytes that are on their way out finish
3:  ldr     w3, [x1, #0x18]
    tbz     w3, #3, 4f                  // BUSY clear
    subs    w2, w2, #1
    b.ne    3b
4:  str     wzr, [x1, #0x30]            // CR: off while the divisor changes
    lsl     x2, x0, #2                  // divisor * 64 = clock * 4 / baud, rounded
    LDI     w3, 115200
    add     x2, x2, x3, lsr #1
    udiv    x2, x2, x3
    lsr     w4, w2, #6
    str     w4, [x1, #0x24]             // IBRD
    and     w4, w2, #0x3f
    str     w4, [x1, #0x28]             // FBRD
    mov     w4, #0x70
    str     w4, [x1, #0x2c]             // LCRH: 8 data bits, FIFO on
1:  mov     w4, #0x301
    str     w4, [x1, #0x30]             // CR: UART on, TX and RX on
    ret

// uart_putc: w0 = byte (kept). Clobbers x1-x3.
// If the transmit FIFO never drains, the UART is dropped for good, so a dead
// UART cannot stall everything else.
uart_putc:
.ifdef SERKBD
    ret                                 // the UART is the keyboard's line: nothing is sent
.else
    ldr     x1, [x28, #V_UART]
    cbz     x1, 3f
    mov     w2, #0x200000
1:  ldr     w3, [x1, #0x18]             // FR
    tbz     w3, #5, 2f                  // TXFF clear: room for one byte
    subs    w2, w2, #1
    b.ne    1b
    str     xzr, [x28, #V_UART]
    ret
2:  str     w0, [x1]
3:  ret
.endif
.endif

// ---------------------------------------------------------------- time

// delay_ms: w0 = milliseconds. Clobbers x0-x3.
delay_ms:
    ldr     x1, [x28, #V_FRQ]
    mul     x0, x0, x1
    mov     x2, #1000
    udiv    x0, x0, x2
    mrs     x1, cntpct_el0
    add     x0, x0, x1
1:  mrs     x1, cntpct_el0
    cmp     x1, x0
    b.lo    1b
    ret

// ---------------------------------------------------------------- exceptions
// Interrupts and SErrors stay masked, so the only exception that can happen
// is a synchronous one from our own level. Its vector slot is base + 0x200.

    .org    0x200
    b       exc_sync

exc_sync:
.ifdef SD_LEAN
    b       halt                        // the owner's board: nothing to recover from
.else
.ifndef LEAN
    ldr     w0, [x28, #V_EXCN]
    add     w0, w0, #1
    str     w0, [x28, #V_EXCN]
    cmp     w0, #8                      // a fault inside the fault report: stop quietly
    b.hi    halt
    mrs     x1, esr_el2
    mrs     x2, elr_el2
    mrs     x3, far_el2
    ldr     x4, [x28, #V_UART]
    eor     x4, x4, x3
    lsr     x4, x4, #12
    cbnz    x4, 1f
    str     xzr, [x28, #V_UART]         // the UART registers themselves faulted: stop using them
1:  adr     x0, s_exc
    bl      kprintf
.endif
    mrs     x0, mpidr_el1
    lsr     x0, x0, #MPIDR_SHIFT
    tst     x0, #3
    b.ne    halt                        // only core 0 can resume
    ldr     x0, [x28, #V_FAULT_PC]
    cbz     x0, halt
    str     xzr, [x28, #V_FAULT_PC]
    ldr     x1, [x28, #V_FAULT_SP]
    mov     sp, x1
    msr     elr_el2, x0
    eret
.endif

.ifdef PI4
// The model view (see defs.inc): MODEL_VGB GB upwards -> RAM GB 0, 1, 2, 4, 5, 6, 7.
pgt_model:
    adr     x7, model_blocks
    mov     x3, #MODEL_VGB
4:  ldrb    w4, [x7], #1
    cmp     w4, #0xff
    b.eq    pgt_back
    lsl     x4, x4, #30
    add     x5, x4, #0x741
    str     x5, [x1, x3, lsl #3]
    add     x3, x3, #1
    b       4b
model_blocks:
    .byte   0, 1, 2, 4, 5, 6, 7, 0xff
    .balign 4
.endif

.ifndef LEAN
s_exc:  .asciz "\n!! exception: esr %x  pc %X  addr %X\n"
.endif
    .balign 4
