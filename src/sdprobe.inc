// sdprobe.inc - SD card test: controller state, then read tests with speed
// and a checksum. Used by the probe image and by the emulator test in test/.

.equ BOUNCE_PIO,    BOUNCE_PA                   // scratch RAM used through the cache
.equ BOUNCE_DMA,    BOUNCE_PA + 0x01000000      // scratch RAM the SD controller writes; never touched through the cache
.equ PIO_BLOCKS,    2048                        // 1 MB for the PIO speed test

// sd_check_mbr: read block 0 and look for the boot-sector signature.
// Returns w0 = 0 if ok.
sd_check_mbr:
    stp     x29, x30, [sp, #-16]!
    mov     x0, #0
    mov     w1, #1
    LDI     x2, BOUNCE_PIO
    bl      sd_read_pio
    cbnz    w0, 1f
    LDI     x2, BOUNCE_PIO
    ldrh    w1, [x2, #510]
    LDI     w3, 0xaa55
    cmp     w1, w3
    b.eq    1f
    mov     w0, #3
    str     w1, [x28, #V_SDERR]
1:  ldp     x29, x30, [sp], #16
    ret

// SD card: controller state, then read tests with speed and a checksum.
st_sd:
    stp     x29, x30, [sp, #-64]!
    stp     x19, x20, [sp, #16]
    stp     x21, x22, [sp, #32]
    stp     x23, x24, [sp, #48]
    LDI     x19, SDHCI_BASE
    ldr     w1, [x19, #SD_STATE]
    ldr     w2, [x19, #SD_CTL]
    ldr     w3, [x19, #SD_CLK]
    ldr     w4, [x19, #SD_CTL2]
    ldr     w5, [x19, #SD_CAPS]
    ldr     w6, [x19, #SD_CAPS + 4]
    ldr     w7, [x19, #SD_VER]
    adr     x0, s_sd1
    bl      kprintf
.ifdef SDCFG_BASE
    LDI     x9, SDCFG_BASE
    ldr     w1, [x9]
    ldr     w2, [x9, #0x44]
    ldr     w3, [x9, #0x1ac]
    ldr     w4, [x19, #SD_INTEN]
    adr     x0, s_sd2
    bl      kprintf
.endif
    mov     w0, #-1
    str     w0, [x19, #SD_INTEN]        // status bits visible, no interrupt lines
    str     wzr, [x19, #SD_SIGEN]
    mov     w20, #1                     // mode 1: card and controller as the firmware left them
    bl      sd_check_mbr
    cbz     w0, 1f
    ldr     w1, [x28, #V_SDERR]
    adr     x0, s_sd3
    bl      kprintf
    bl      sd_recover
    mov     w20, #2                     // mode 2: start the card ourselves
    bl      sd_init
    cbz     w0, 5f
    mov     w1, w0
    ldr     w2, [x28, #V_SDERR]
    adr     x0, s_sd4
    bl      kprintf
    b       9f
5:  bl      sd_check_mbr
    cbz     w0, 1f
    ldr     w1, [x28, #V_SDERR]
    adr     x0, s_sd5
    bl      kprintf
    b       9f
1:  str     w20, [x28, #V_SDMODE]
    LDI     x0, TEST_LBA                // header of the test area
    mov     w1, #1
    LDI     x2, BOUNCE_PIO
    bl      sd_read_pio
    LDI     x2, BOUNCE_PIO
    ldr     w1, [x2]
    ldr     w21, [x2, #4]               // number of pattern blocks
    ldr     w22, [x2, #8]               // their CRC-32
    LDI     w3, TEST_MAGIC
    cmp     w0, #0
    ccmp    w1, w3, #0, eq
    b.eq    2f
    mov     w2, w20
    adr     x0, s_sd6
    bl      kprintf
    b       9f
2:  mov     w3, #0x8000                 // at most 16 MB in one request
    cmp     w21, w3
    csel    w21, w21, w3, ls
    mrs     x23, cntpct_el0             // speed with PIO: 1 MB
    LDI     x0, TEST_DATA_LBA
    mov     w1, #PIO_BLOCKS
    LDI     x2, BOUNCE_PIO
    bl      sd_read_pio
    mrs     x1, cntpct_el0
    sub     x1, x1, x23
    cbnz    w0, 7f
    ldr     x2, [x28, #V_FRQ]
    lsl     x2, x2, #10                 // 1024 KB * ticks per second
    udiv    x23, x2, x1                 // KB/s
    LDI     x2, BOUNCE_PIO              // block numbers stored in the first and last block
    ldr     w3, [x2, #4]
    LDI     x4, (PIO_BLOCKS-1)*512+4
    ldr     w4, [x2, x4]
    LDI     w5, TEST_DATA_LBA
    cmp     w3, w5
    add     w5, w5, #(PIO_BLOCKS - 1)
    ccmp    w4, w5, #0, eq
    b.ne    6f
    ldr     w0, [x19, #SD_CAPS]
    tbnz    w0, #19, 4f                 // ADMA2 supported?
    mov     w1, w20
    mov     x2, x23
    adr     x0, s_sd11
    bl      kprintf
    b       9f
4:  mrs     x24, cntpct_el0             // speed with DMA: the whole test area
    LDI     x0, TEST_DATA_LBA
    mov     w1, w21
    LDI     x2, BOUNCE_DMA
    bl      sd_read_dma
    mrs     x1, cntpct_el0
    sub     x1, x1, x24
    cbnz    w0, 8f
    ldr     x2, [x28, #V_FRQ]
    lsr     w3, w21, #1                 // KB read
    mul     x2, x2, x3
    udiv    x24, x2, x1                 // KB/s
    LDI     x0, BOUNCE_DMA
    ldr     x1, [x28, #V_NCOFF]
    add     x0, x0, x1
    lsl     x1, x21, #9
    bl      crc32
    cmp     w0, w22
    adr     x4, s_ok
    adr     x5, s_bad
    csel    x4, x4, x5, eq
    mov     w1, w20
    mov     x2, x23
    mov     x3, x24
    adr     x0, s_sd7
    bl      kprintf
    b       9f
6:  adr     x0, s_sd8                   // PIO data is not what the image builder wrote
    mov     w1, w3
    mov     w2, w4
    bl      kprintf
    b       9f
7:  ldr     w1, [x28, #V_SDERR]
    adr     x0, s_sd9
    bl      kprintf
    b       9f
8:  ldr     w1, [x28, #V_SDERR]
    mov     x2, x23
    adr     x0, s_sd10
    bl      kprintf
9:  ldp     x23, x24, [sp, #48]
    ldp     x21, x22, [sp, #32]
    ldp     x19, x20, [sp, #16]
    ldp     x29, x30, [sp], #64
    ret

s_sd1:      .asciz "sd: state %x ctl %x clk %x ctl2 %x caps %x %x ver %x\n"
s_sd2:      .asciz "sd cfg: ctrl %x pinsel %x max50 %x  inten %x\n"
s_sd3:      .asciz "sd: read with the firmware's card setup failed (%x), starting the card myself\n"
s_sd4:      .asciz "sd: card start failed at step %d (%x)\n"
s_sd5:      .asciz "sd: read failed after own card start (%x)\n"
s_sd6:      .asciz "sd: reads work but no test area found (%x), mode %d\n"
s_sd7:      .asciz "sd ok, mode %d: PIO %d KB/s  DMA %d KB/s  checksum %s\n"
s_sd8:      .asciz "sd: wrong data from PIO read (%x %x)\n"
s_sd9:      .asciz "sd: PIO speed test failed (%x)\n"
s_sd10:     .asciz "sd: DMA read failed (%x); PIO works at %d KB/s\n"
s_sd11:     .asciz "sd ok, mode %d: PIO %d KB/s  (controller reports no ADMA2, DMA not tried)\n"
s_ok:       .asciz "ok"
s_bad:      .asciz "WRONG"
    .balign 4
