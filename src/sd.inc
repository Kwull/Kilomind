// sd.inc - read blocks from the SD card through the standard SDHCI controller.
//
// Read only: this file contains no write command, so it cannot damage a card.
// Two ways to get data: PIO (the CPU pulls every word out of the controller,
// simple but slow) and ADMA2 (the controller writes straight into RAM).
// Cards are addressed by block number, which holds for every SDHC/SDXC card
// (4 GB and larger).

.equ SD_ARG2,       0x00
.equ SD_BLK,        0x04                // block size (low 16 bits) and block count (high 16)
.equ SD_ARG,        0x08
.equ SD_CMD,        0x0c                // transfer mode (low 16 bits) and command (high 16)
.equ SD_RESP,       0x10
.equ SD_DATA,       0x20
.equ SD_STATE,      0x24
.equ SD_CTL,        0x28                // host control 1; power control is the next byte
.equ SD_PWR,        0x29
.equ SD_CLK,        0x2c
.equ SD_TMO,        0x2e
.equ SD_RST,        0x2f
.equ SD_INT,        0x30                // status: normal bits low, error bits high
.equ SD_INTEN,      0x34
.equ SD_SIGEN,      0x38
.equ SD_CTL2,       0x3c                // host control 2 is the high 16 bits
.equ SD_CAPS,       0x40
.equ SD_ADMA,       0x58
.equ SD_VER,        0xfc                // host version is the high 16 bits

// command words: (command register << 16) | transfer mode.
// Command register = (index << 8) | response type and checks.
.equ X_GO_IDLE,     0x00000000          // CMD0
.equ X_ALL_CID,     0x02090000          // CMD2
.equ X_SEND_RCA,    0x031a0000          // CMD3
.equ X_SELECT,      0x071b0000          // CMD7
.equ X_IF_COND,     0x081a0000          // CMD8
.equ X_READ_ONE,    0x113a0010          // CMD17: read, one block
.equ X_READ_PIO,    0x123a0036          // CMD18: read, many blocks, counted, stop sent by the controller
.equ X_READ_DMA,    0x123a0037          // the same with DMA
.equ X_APP,         0x371a0000          // CMD55
.equ X_BUSWIDTH,    0x061a0000          // ACMD6
.equ X_SWITCH,      0x063a0010          // CMD6: switch function, answers with 64 bytes of data
.equ X_OPCOND,      0x29020000          // ACMD41

// sd_wait: w0 = status bits to wait for. Returns w0 = status register,
// 0 after 4 seconds without any of them. Bit 15 set means the controller
// reported an error (details in bits 16..31). Clobbers x1-x5.
// sd_wait_long is the same with 64 seconds, for a whole DMA transfer.
sd_wait_long:
    mov     w5, #6
    b       sd_wait_n
sd_wait:
    mov     w5, #2
sd_wait_n:
    LDI     x1, SDHCI_BASE
    orr     w0, w0, #0x8000
    mrs     x2, cntpct_el0
    ldr     x3, [x28, #V_FRQ]
    lsl     x3, x3, x5
    add     x2, x2, x3
1:  ldr     w4, [x1, #SD_INT]
    tst     w4, w0
    b.ne    2f
    mrs     x5, cntpct_el0
    cmp     x5, x2
    b.lo    1b
    mov     w4, #0
2:  mov     w0, w4
    ret

// sd_cmd: w0 = (command << 16) | transfer mode, w1 = argument.
// Returns w0 = first response word, w1 = 0 if ok, 1 = timeout, else the status
// register with the error bits. Clobbers x2-x9.
sd_cmd:
    stp     x29, x30, [sp, #-32]!
    stp     x19, x20, [sp, #16]
    mov     w19, w0
    mov     w20, w1
    LDI     x9, SDHCI_BASE
    mov     w2, #0x1000000
1:  ldr     w3, [x9, #SD_STATE]         // wait until the command and data lines are free
    tst     w3, #3
    b.eq    2f
    subs    w2, w2, #1
    b.ne    1b
    b       7f
2:  mov     w3, #-1
    str     w3, [x9, #SD_INT]           // clear old status
    str     w20, [x9, #SD_ARG]
    str     w19, [x9, #SD_CMD]          // this starts the command
    mov     w0, #1                      // "command complete"
    bl      sd_wait
    cbz     w0, 7f
    mov     w1, w0
    tbnz    w0, #15, 8f
    LDI     x9, SDHCI_BASE
    mov     w3, #1
    str     w3, [x9, #SD_INT]
    ldr     w0, [x9, #SD_RESP]
    mov     w1, #0
    b       9f
7:  mov     w1, #1
8:
.ifndef LEAN
    str     w1, [x28, #V_SDERR]
.endif
9:  ldp     x19, x20, [sp, #16]
    ldp     x29, x30, [sp], #32
    ret

.ifndef SD_LEAN
// sd_recover: after a failed command, reset the command and data state
// machines of the controller (not the card). Clobbers x0-x2.
sd_recover:
    LDI     x1, SDHCI_BASE
    mov     w0, #6
    strb    w0, [x1, #SD_RST]
    mov     w2, #0x100000
1:  ldrb    w0, [x1, #SD_RST]
    tst     w0, #6
    b.eq    2f
    subs    w2, w2, #1
    b.ne    1b
2:  ret
.endif

.ifndef SD_LEAN
// sd_read_pio: x0 = first block, w1 = number of blocks (1..65535),
// x2 = destination. Returns w0 = 0 if ok.
sd_read_pio:
    stp     x29, x30, [sp, #-48]!
    stp     x19, x20, [sp, #16]
    stp     x21, x22, [sp, #32]
    mov     x21, x0
    mov     w19, w1
    mov     x20, x2
    LDI     x9, SDHCI_BASE
    lsl     w3, w19, #16
    orr     w3, w3, #0x200              // 512-byte blocks
    str     w3, [x9, #SD_BLK]
    LDI     w0, X_READ_ONE
    LDI     w3, X_READ_PIO
    cmp     w19, #1
    csel    w0, w0, w3, eq
    mov     w1, w21
    bl      sd_cmd
    mov     w0, w1
    cbnz    w0, 9f
1:  mov     w0, #0x20                   // "a block is waiting in the buffer"
    bl      sd_wait
    cbz     w0, 7f
    tbnz    w0, #15, 8f
    LDI     x9, SDHCI_BASE
    mov     w3, #0x20
    str     w3, [x9, #SD_INT]
    mov     w4, #128
2:  ldr     w5, [x9, #SD_DATA]
    str     w5, [x20], #4
    subs    w4, w4, #1
    b.ne    2b
    subs    w19, w19, #1
    b.ne    1b
    mov     w0, #2                      // "transfer complete"
    bl      sd_wait
    cbz     w0, 7f
    tbnz    w0, #15, 8f
    LDI     x9, SDHCI_BASE
    mov     w3, #2
    str     w3, [x9, #SD_INT]
    mov     w0, #0
    b       9f
7:  mov     w0, #1
8:
.ifndef LEAN
    str     w0, [x28, #V_SDERR]
.endif
9:  ldp     x21, x22, [sp, #32]
    ldp     x19, x20, [sp, #16]
    ldp     x29, x30, [sp], #48
    ret

.endif

// sd_read_dma: x0 = first block, w1 = number of blocks (1..65535),
// x2 = destination, physical address below 4 GB. The controller writes the
// data into RAM itself (ADMA2 with 32 KB pieces). Read the result through the
// uncached view. Returns w0 = 0 if ok.
sd_read_dma:
    stp     x29, x30, [sp, #-32]!
    stp     x19, x20, [sp, #16]
    mov     x20, x0
    mov     w19, w1
    adr     x3, adma_tbl
    ldr     x4, [x28, #V_NCOFF]
    add     x4, x3, x4
    lsl     x5, x19, #9                 // bytes still to describe
    mov     x6, x2
1:  mov     x7, #0x8000
    cmp     x5, x7
    csel    x7, x5, x7, lo
    lsl     w8, w7, #16                 // length in the high 16 bits
    add     w8, w8, #0x21               // valid, "transfer data" (low bits are free)
    subs    x5, x5, x7
    b.ne    2f
    orr     w8, w8, #2                  // last piece
2:  str     w8, [x4], #4
    str     w6, [x4], #4
    add     x6, x6, x7
    cbnz    x5, 1b
    dsb     sy
    LDI     x9, SDHCI_BASE
    ldrh    w8, [x9, #SD_CTL2 + 2]
    bic     w8, w8, #0x3000             // no version-4 mode, no 64-bit addressing: the
    strh    w8, [x9, #SD_CTL2 + 2]      // descriptors above are the 32-bit kind
    ldrb    w8, [x9, #SD_CTL]
    bic     w8, w8, #0x18
    orr     w8, w8, #0x10               // DMA type: ADMA2 with 32-bit addresses
    strb    w8, [x9, #SD_CTL]
    str     w3, [x9, #SD_ADMA]
    str     wzr, [x9, #SD_ADMA + 4]
    lsl     w3, w19, #16
    orr     w3, w3, #0x200
    str     w3, [x9, #SD_BLK]
    LDI     w0, X_READ_DMA
    mov     w1, w20
    bl      sd_cmd
    mov     w0, w1
    cbnz    w0, 9f
    mov     w0, #2                      // "transfer complete"
    bl      sd_wait_long
    cbz     w0, 7f
    tbnz    w0, #15, 8f
    LDI     x9, SDHCI_BASE
    mov     w3, #2
    str     w3, [x9, #SD_INT]
    mov     w0, #0
    b       9f
7:  mov     w0, #1
8:
.ifndef LEAN
    str     w0, [x28, #V_SDERR]
.endif
9:  ldp     x19, x20, [sp, #16]
    ldp     x29, x30, [sp], #32
    ret

.ifdef SD_LEAN
// The card start for the owner's Raspberry Pi 4 and nothing else: power the
// card off and on, 1.8 V signals, 4 data lines, DDR50 (50 MHz, data on both
// clock edges; 43 MB/s measured). The SD controller's base clock is 100 MHz
// (reported by the firmware on that board). A card that cannot do this fails;
// the general start with its fallbacks is the other half of this file.

// sd_clock: w0 = N, card clock = 100 MHz / (2N). Clobbers x2, x4, x5, x9.
sd_clock:
    LDI     x9, SDHCI_BASE
    strh    wzr, [x9, #SD_CLK]
    lsl     w4, w0, #8
    orr     w4, w4, #1                  // internal clock on
    strh    w4, [x9, #SD_CLK]
    mov     w2, #0x100000
1:  ldrh    w5, [x9, #SD_CLK]
    tbnz    w5, #1, 2f                  // stable
    subs    w2, w2, #1
    b.ne    1b
2:  orr     w4, w4, #4                  // clock out to the card
    strh    w4, [x9, #SD_CLK]
    ret

// sd_gpio: w0 = pin of the firmware's port expander (4 = card signals at 1.8 V,
// 6 = card power), w1 = state. Clobbers x0-x7.
sd_gpio:
    stp     x29, x30, [sp, #-16]!
    adr     x2, tpl_gpio
    add     w0, w0, #128
    stp     w0, w1, [x2, #20]
    mov     x0, x2
    adr     x1, mboxbuf2
    bl      mbox_send
    ldp     x29, x30, [sp], #16
    ret

tpl_gpio:
    .word   tpl_gpio_end - tpl_gpio, 0
    PTAG    0x00038041, 8, 8            // set a pin of the port expander
    .word   0, 0
    .word   0
tpl_gpio_end:

// sd_init: returns w0 = 0 if ok.
sd_init:
    stp     x29, x30, [sp, #-32]!
    str     x19, [sp, #16]
    mov     w0, #6                      // card power off, signals at 3.3 V
    mov     w1, #0
    bl      sd_gpio
    mov     w0, #4
    mov     w1, #0
    bl      sd_gpio
    LDI     x9, SDHCI_BASE
    mov     w0, #-1
    str     w0, [x9, #SD_INTEN]         // let all status bits show up
    str     wzr, [x9, #SD_SIGEN]        // but never raise an interrupt
    strh    wzr, [x9, #SD_CTL2 + 2]
    mov     w0, #30
    bl      delay_ms
    mov     w0, #6
    mov     w1, #1
    bl      sd_gpio
    mov     w0, #30
    bl      delay_ms
    LDI     x9, SDHCI_BASE
    mov     w0, #0x0f                   // card power on, 3.3 V
    strb    w0, [x9, #SD_PWR]
    mov     w0, #0x0e
    strb    w0, [x9, #SD_TMO]           // longest data timeout
    strb    wzr, [x9, #SD_CTL]          // one data line, normal speed
    mov     w0, #125                    // 400 kHz
    bl      sd_clock
    mov     w0, #2
    bl      delay_ms
    LDI     w0, X_GO_IDLE
    mov     w1, #0
    bl      sd_cmd
    cbnz    w1, 9f
    LDI     w0, X_IF_COND
    mov     w1, #0x1aa                  // 2.7-3.6 V, check pattern
    bl      sd_cmd
    cbnz    w1, 9f
    mov     w19, #1000                  // the card may need up to a second
2:  LDI     w0, X_APP
    mov     w1, #0
    bl      sd_cmd
    cbnz    w1, 9f
    LDI     w0, X_OPCOND
    LDI     w1, 0x51ff8000              // high capacity, 1.8 V signals wanted, full power allowed
    bl      sd_cmd
    cbnz    w1, 9f
    tbnz    w0, #31, 3f                 // card is ready
    mov     w0, #1
    bl      delay_ms
    subs    w19, w19, #1
    b.ne    2b
    mov     w1, #1
    b       9f
3:  LDI     w0, 0x0b1a0000              // CMD11: switch the signal voltage
    mov     w1, #0
    bl      sd_cmd
    cbnz    w1, 9f
    LDI     x9, SDHCI_BASE
    ldrh    w0, [x9, #SD_CLK]           // clock off, both ends to 1.8 V, clock on
    bic     w0, w0, #4
    strh    w0, [x9, #SD_CLK]
    mov     w0, #8
    strh    w0, [x9, #SD_CTL2 + 2]
    mov     w0, #4
    mov     w1, #1
    bl      sd_gpio
    mov     w0, #10
    bl      delay_ms
    LDI     x9, SDHCI_BASE
    ldrh    w0, [x9, #SD_CLK]
    orr     w0, w0, #4
    strh    w0, [x9, #SD_CLK]
    mov     w0, #2
    bl      delay_ms
    LDI     w0, X_ALL_CID
    mov     w1, #0
    bl      sd_cmd
    cbnz    w1, 9f
    LDI     w0, X_SEND_RCA
    mov     w1, #0
    bl      sd_cmd
    cbnz    w1, 9f
    and     w19, w0, #0xffff0000        // card address
    LDI     w0, X_SELECT
    mov     w1, w19
    bl      sd_cmd
    cbnz    w1, 9f
    LDI     w0, X_APP
    mov     w1, w19
    bl      sd_cmd
    cbnz    w1, 9f
    LDI     w0, X_BUSWIDTH
    mov     w1, #2                      // four data lines
    bl      sd_cmd
    cbnz    w1, 9f
    LDI     x9, SDHCI_BASE
    mov     w0, #2
    strb    w0, [x9, #SD_CTL]
    mov     w0, #2                      // 25 MHz
    bl      sd_clock
    LDI     w3, 0x10040                 // command 6 answers with one block of 64 bytes
    str     w3, [x9, #SD_BLK]
    LDI     w0, X_SWITCH
    LDI     w1, 0x80fffff4              // function group 1 to mode 4, DDR50
    bl      sd_cmd
    cbnz    w1, 9f
    mov     w0, #0x20
    bl      sd_wait
    LDI     x9, SDHCI_BASE
    mov     w4, #16                     // the answer is read and not looked at
5:  ldr     w5, [x9, #SD_DATA]
    subs    w4, w4, #1
    b.ne    5b
    mov     w0, #2
    bl      sd_wait
    mov     w0, #1
    bl      delay_ms
    LDI     x9, SDHCI_BASE
    mov     w3, #-1
    str     w3, [x9, #SD_INT]
    strh    wzr, [x9, #SD_CLK]
    mov     w0, #6
    strb    w0, [x9, #SD_CTL]           // four data lines, high-speed timing
    mov     w0, #0x0c
    strh    w0, [x9, #SD_CTL2 + 2]      // 1.8 V, DDR50
    mov     w0, #1                      // 50 MHz
    bl      sd_clock
    mov     w1, #0
9:  mov     w0, w1
    ldr     x19, [sp, #16]
    ldp     x29, x30, [sp], #32
    ret
.else
// sd_clock: w0 = wanted card clock in kHz. The base clock is the one the firmware
// reported (V_SDBASE), else the one in the capability register (200 MHz if it
// does not say). The clock really set is kept in V_SDKHZ. Clobbers x1-x5, x9.
sd_clock:
    LDI     x9, SDHCI_BASE
    strh    wzr, [x9, #SD_CLK]
    ldr     w1, [x9, #SD_CAPS]
    ubfx    w1, w1, #8, #8
    cmp     w1, #0
    mov     w2, #200
    csel    w1, w2, w1, eq
    mov     w2, #1000
    mul     w1, w1, w2                  // base clock in kHz
    ldr     w2, [x28, #V_SDBASE]
    cmp     w2, #0
    csel    w1, w1, w2, eq
    lsl     w2, w0, #1
    add     w3, w1, w2
    sub     w3, w3, #1
    udiv    w3, w3, w2                  // N = ceil(base / (2 * wanted)); card clock = base / (2N)
    cmp     w1, w0
    csel    w3, wzr, w3, ls             // base already slow enough: N = 0 means "not divided"
    lsl     w4, w3, #1
    udiv    w4, w1, w4
    cmp     w3, #0
    csel    w4, w1, w4, eq
    str     w4, [x28, #V_SDKHZ]
    and     w4, w3, #0xff
    lsl     w4, w4, #8
    ubfx    w5, w3, #8, #2
    orr     w4, w4, w5, lsl #6
    orr     w4, w4, #1                  // internal clock on
    strh    w4, [x9, #SD_CLK]
    mov     w2, #0x100000
1:  ldrh    w5, [x9, #SD_CLK]
    tbnz    w5, #1, 2f                  // stable
    subs    w2, w2, #1
    b.ne    1b
2:  orr     w4, w4, #4                  // clock out to the card
    strh    w4, [x9, #SD_CLK]
    ret

.ifdef SD_UHS
// sd_gpio: w0 = pin of the firmware's port expander (4 = card signals at 1.8 V,
// 6 = card power), w1 = state. Clobbers x0-x7.
sd_gpio:
.ifdef VIRT
    ret                                 // emulator test of the fast modes: no port expander
.endif
.ifndef VIRT
    stp     x29, x30, [sp, #-16]!
    adr     x2, tpl_gpio
    add     w0, w0, #128
    stp     w0, w1, [x2, #20]
    mov     x0, x2
    adr     x1, mboxbuf2
    bl      mbox_send
    ldp     x29, x30, [sp], #16
    ret
.endif

.ifndef VIRT
tpl_gpio:
    .word   tpl_gpio_end - tpl_gpio, 0
    PTAG    0x00038041, 8, 8            // set a pin of the port expander
    .word   0, 0
    .word   0
tpl_gpio_end:
tpl_sdclk:
    .word   tpl_sdclk_end - tpl_sdclk, 0
    PTAG    0x00030002, 8, 4            // clock rate of clock 12, the SD controller's
    .word   12, 0
    .word   0
tpl_sdclk_end:
.endif

// sd_tune: let the controller find the moment to sample the data lines: the
// card sends a known block (command 19) up to 40 times while the controller
// tries its delays. Returns w0 = 0 if it found one. Clobbers x1-x6, x9.
sd_tune:
    stp     x29, x30, [sp, #-32]!
    stp     x19, x20, [sp, #16]
    LDI     x9, SDHCI_BASE
    ldrh    w0, [x9, #SD_CTL2 + 2]
    orr     w0, w0, #0x40               // "execute tuning"
    strh    w0, [x9, #SD_CTL2 + 2]
    mov     w0, #0x20                   // only "a block has arrived" is recorded while tuning:
    str     w0, [x9, #SD_INTEN]         // blocks with errors are part of it
    mov     w19, #0
1:  add     w19, w19, #1
    mov     w0, #1
    bl      delay_ms
    LDI     x9, SDHCI_BASE
    mov     w1, #0x100000
11: ldr     w0, [x9, #SD_STATE]
    tst     w0, #3
    b.eq    12f
    subs    w1, w1, #1
    b.ne    11b
12: mov     w0, #-1
    str     w0, [x9, #SD_INT]
    LDI     w0, 0x7040                  // a block of 64 bytes
    strh    w0, [x9, #SD_BLK]
    str     wzr, [x9, #SD_ARG]
    LDI     w0, 0x133a0010              // CMD19
    str     w0, [x9, #SD_CMD]
    mrs     x2, cntpct_el0
    ldr     x3, [x28, #V_FRQ]
    add     x2, x2, x3, lsr #3          // 125 ms
    mov     w20, #1                     // reason for a failure: 1 = no block arrived
2:  ldr     w0, [x9, #SD_INT]
    tbnz    w0, #5, 3f
    mrs     x3, cntpct_el0
    cmp     x3, x2
    b.lo    2b
    b       8f
3:  ldrh    w0, [x9, #SD_CTL2 + 2]
    mov     w20, #3                     // 3 = finished without a result
    tbz     w0, #6, 4f                  // the controller has finished
    mov     w20, #2                     // 2 = not finished after 40 blocks
    cmp     w19, #40
    b.lo    1b
8:  ldrh    w0, [x9, #SD_CTL2 + 2]      // no success: back to the fixed sampling clock
    bic     w0, w0, #0xc0
    strh    w0, [x9, #SD_CTL2 + 2]
    orr     w20, w20, w19, lsl #8
    str     w20, [x28, #V_SDTUNE]
    mov     w0, #1
    b       9f
4:  tbz     w0, #7, 8b
    mov     w0, #0
9:  mov     w1, #-1
    str     w1, [x9, #SD_INT]
    str     w1, [x9, #SD_INTEN]
    ldp     x19, x20, [sp, #16]
    ldp     x29, x30, [sp], #32
    ret

// sd_slow: after a failure in a fast mode, start the card again in the plain
// 3.3 V mode. Returns w0 = 1 if it did, 0 if the card was in that mode already.
sd_slow:
    ldr     w0, [x28, #V_SDUHS]
    cbz     w0, 1f
    stp     x29, x30, [sp, #-16]!
    sub     w0, w0, #1
    str     w0, [x28, #V_SDUHS]
    mov     w0, #11
    str     w0, [x28, #V_SDFAIL]
    bl      sd_recover
    bl      sd_init
    ldp     x29, x30, [sp], #16
    mov     w0, #1
1:  ret
.endif

// sd_init: full start of the card from the idle state, 4 data lines. Speed:
// 50 MHz ("high speed") where the card can, else 25 MHz. With SD_UHS (Pi 4) and
// V_SDUHS set it first asks the card for 1.8 V signals and then for the fastest
// of SDR104, SDR50 and SDR25, with tuning; the card's power is switched off and
// on before, because a card leaves 1.8 V no other way. If any step of the fast
// way fails it starts over without it. Used when the state left by the firmware
// does not work (and always in QEMU, where no firmware has touched the card).
// Returns w0 = 0 if ok, else the number of the step that failed.
sd_init:
    stp     x29, x30, [sp, #-48]!
    stp     x19, x20, [sp, #16]
    stp     x21, x22, [sp, #32]
0:  LDI     x9, SDHCI_BASE
    mov     w0, #-1
    str     w0, [x9, #SD_INTEN]         // let all status bits show up
    str     wzr, [x9, #SD_SIGEN]        // but never raise an interrupt
.ifdef SD_UHS
    mov     w0, #6                      // card power off, signals back to 3.3 V
    mov     w1, #0
    bl      sd_gpio
    mov     w0, #4
    mov     w1, #0
    bl      sd_gpio
    LDI     x9, SDHCI_BASE
    strh    wzr, [x9, #SD_CTL2 + 2]
    mov     w0, #30
    bl      delay_ms
    mov     w0, #6
    mov     w1, #1
    bl      sd_gpio
    mov     w0, #30
    bl      delay_ms
.ifndef VIRT
    adr     x0, tpl_sdclk               // the controller's base clock, in kHz
    adr     x1, mboxbuf2
    bl      mbox_send
    adr     x1, mboxbuf2
    ldr     x2, [x28, #V_NCOFF]
    add     x1, x1, x2
    ldr     w1, [x1, #24]
    mov     w2, #1000
    udiv    w1, w1, w2
    cmp     w0, #0
    csel    w1, w1, wzr, eq
    str     w1, [x28, #V_SDBASE]
.endif
    LDI     x9, SDHCI_BASE
.endif
    str     wzr, [x28, #V_SDFUNC]
    ldrb    w0, [x9, #SD_PWR]
    tbnz    w0, #0, 1f
    mov     w0, #0x0f                   // card power on, 3.3 V
    strb    w0, [x9, #SD_PWR]
1:  mov     w0, #400
    bl      sd_clock
    mov     w0, #0x0e
    strb    w0, [x9, #SD_TMO]           // longest data timeout
    ldrb    w0, [x9, #SD_CTL]
    bic     w0, w0, #0x06               // one data line, normal speed
    strb    w0, [x9, #SD_CTL]
    mov     w0, #2
    bl      delay_ms
    mov     w21, #1                     // step counter for the error report
    LDI     w0, X_GO_IDLE
    mov     w1, #0
    bl      sd_cmd
    cbnz    w1, 9f
    mov     w21, #2
    LDI     w0, X_IF_COND
    mov     w1, #0x1aa                  // 2.7-3.6 V, check pattern
    bl      sd_cmd
    cbnz    w1, 9f
    mov     w21, #3
    mov     w20, #1000                  // the card may need up to a second
2:  LDI     w0, X_APP
    mov     w1, #0
    bl      sd_cmd
    cbnz    w1, 9f
    LDI     w1, 0x40ff8000              // high capacity supported, 2.7-3.6 V
.ifdef SD_UHS
    ldr     w0, [x28, #V_SDUHS]
    cbz     w0, 21f
    LDI     w1, 0x51ff8000              // and: 1.8 V signals wanted, full power allowed
21:
.endif
    LDI     w0, X_OPCOND
    bl      sd_cmd
    cbnz    w1, 9f
    tbnz    w0, #31, 3f                 // card is ready
    mov     w0, #1
    bl      delay_ms
    subs    w20, w20, #1
    b.ne    2b
    b       9f
3:
.ifdef SD_UHS
    ldr     w1, [x28, #V_SDUHS]
.ifndef SD_UHS_FORCE
    tst     w0, #0x01000000             // bit 24 of the answer: the card agrees to 1.8 V
    csel    w1, w1, wzr, ne
.endif
    ldr     w2, [x28, #V_SDUHS]
    str     w1, [x28, #V_SDUHS]
    cbnz    w1, 30f
    cbz     w2, 31f
    mov     w2, #10                     // asked and the card said no
    str     w2, [x28, #V_SDFAIL]
    b       31f
30: mov     w21, #8
    LDI     w0, 0x0b1a0000              // CMD11: switch the signal voltage
    mov     w1, #0
    bl      sd_cmd
.ifndef SD_UHS_FORCE
    cbnz    w1, 9f
.else
    bl      sd_recover                  // emulator: its card does not know this command
.endif
    LDI     x9, SDHCI_BASE
    ldrh    w0, [x9, #SD_CLK]           // clock off, both ends to 1.8 V, clock on
    bic     w0, w0, #4
    strh    w0, [x9, #SD_CLK]
    ldrh    w0, [x9, #SD_CTL2 + 2]
    orr     w0, w0, #8
    strh    w0, [x9, #SD_CTL2 + 2]
    mov     w0, #4
    mov     w1, #1
    bl      sd_gpio
    mov     w0, #10
    bl      delay_ms
    LDI     x9, SDHCI_BASE
    ldrh    w0, [x9, #SD_CLK]
    orr     w0, w0, #4
    strh    w0, [x9, #SD_CLK]
    mov     w0, #2
    bl      delay_ms
    mov     w21, #12
    LDI     x9, SDHCI_BASE
    ldr     w0, [x9, #SD_STATE]         // the card lets go of the data lines when it has switched
    ubfx    w0, w0, #20, #4
    cmp     w0, #15
    b.ne    9f
31:
.endif
    mov     w21, #4
    LDI     w0, X_ALL_CID
    mov     w1, #0
    bl      sd_cmd
    cbnz    w1, 9f
    mov     w21, #5
    LDI     w0, X_SEND_RCA
    mov     w1, #0
    bl      sd_cmd
    cbnz    w1, 9f
    and     w19, w0, #0xffff0000        // card address
    mov     w21, #6
    LDI     w0, X_SELECT
    mov     w1, w19
    bl      sd_cmd
    cbnz    w1, 9f
    mov     w21, #7
    LDI     w0, X_APP
    mov     w1, w19
    bl      sd_cmd
    cbnz    w1, 9f
    LDI     w0, X_BUSWIDTH
    mov     w1, #2                      // four data lines
    bl      sd_cmd
    cbnz    w1, 9f
    LDI     x9, SDHCI_BASE
    ldrb    w0, [x9, #SD_CTL]
    orr     w0, w0, #2
    strb    w0, [x9, #SD_CTL]
    LDI     w0, 25000
    bl      sd_clock
    // Faster modes: ask the card to switch with command 6 and read its 64-byte
    // answer, which names the mode now in use. Mode 1 is "high speed" (50 MHz);
    // at 1.8 V there are also 2 (SDR50, 100 MHz) and 3 (SDR104, 208 MHz), tried
    // fastest first. If the card says no to all it stays at 25 MHz, which works.
    mov     w22, #1
.ifdef SD_UHS
    ldr     w0, [x28, #V_SDUHS]         // level 2: SDR104 first; level 1: DDR50, which needs no tuning
    cmp     w0, #2
    mov     w1, #3
    csel    w22, w1, w22, eq
    cmp     w0, #1
    mov     w1, #4
    csel    w22, w1, w22, eq
.endif
4:  LDI     x9, SDHCI_BASE
    LDI     w3, 0x10040                 // one block of 64 bytes
    str     w3, [x9, #SD_BLK]
    LDI     w0, X_SWITCH
    LDI     w1, 0x80fffff0              // set function group 1 to this mode
    orr     w1, w1, w22
    bl      sd_cmd
    cbnz    w1, 7f
    mov     w0, #0x20
    bl      sd_wait
    cbz     w0, 7f
    tbnz    w0, #15, 7f
    LDI     x9, SDHCI_BASE
    mov     w3, #0x20
    str     w3, [x9, #SD_INT]
    mov     w4, #16
    mov     w20, #0
5:  ldr     w5, [x9, #SD_DATA]
    cmp     w4, #12                     // the fifth word holds byte 16: the function now selected
    csel    w20, w5, w20, eq
    subs    w4, w4, #1
    b.ne    5b
    mov     w0, #2
    bl      sd_wait
    LDI     x9, SDHCI_BASE
    mov     w3, #2
    str     w3, [x9, #SD_INT]
    and     w20, w20, #0xf
    cmp     w20, w22
    b.eq    6f
    cmp     w22, #4                     // not this one: the next slower (after DDR50 that is mode 1)
    mov     w0, #2
    csel    w22, w0, w22, eq
    subs    w22, w22, #1
    b.ne    4b
    b       8f
6:  mov     w0, #1
    bl      delay_ms
    LDI     x9, SDHCI_BASE
    strh    wzr, [x9, #SD_CLK]
    ldrb    w0, [x9, #SD_CTL]
    orr     w0, w0, #4                  // controller: high-speed timing
    strb    w0, [x9, #SD_CTL]
.ifdef SD_UHS
    ldr     w0, [x28, #V_SDUHS]
    cbz     w0, 61f
    ldrh    w0, [x9, #SD_CTL2 + 2]      // and which of the 1.8 V modes
    bic     w0, w0, #7
    orr     w0, w0, w22
    strh    w0, [x9, #SD_CTL2 + 2]
61:
.endif
    cmp     w22, #4                     // 50, 100, 200 MHz for modes 1, 2, 3; DDR50 is 50 MHz
    mov     w1, #1
    csel    w1, w1, w22, eq
    LDI     w0, 25000
    lsl     w0, w0, w1
    bl      sd_clock
    str     w22, [x28, #V_SDFUNC]
.ifdef SD_UHS
    cmp     w22, #2
    b.lo    8f
    cmp     w22, #4
    b.eq    8f
    mov     w21, #9
    bl      sd_tune
    cbnz    w0, 9f
.endif
    b       8f
7:  bl      sd_recover
8:  mov     w21, #0
9:
.ifdef SD_UHS
    cbz     w21, 91f                    // a failure on a fast way: once more, one level down
    ldr     w0, [x28, #V_SDUHS]
    cbz     w0, 91f
    sub     w0, w0, #1
    str     w0, [x28, #V_SDUHS]
    str     w21, [x28, #V_SDFAIL]
    bl      sd_recover
    b       0b
91:
.endif
    mov     w0, w21
    ldp     x21, x22, [sp, #32]
    ldp     x19, x20, [sp, #16]
    ldp     x29, x30, [sp], #48
    ret

.endif

.ifndef NOCRC
// crc32: x0 = address, x1 = length in bytes (multiple of 8). Returns w0.
// Same CRC-32 as zlib and gzip use.
crc32:
    mov     w2, #-1
1:  ldr     x3, [x0], #8
    crc32x  w2, w2, x3
    subs    x1, x1, #8
    b.ne    1b
    mvn     w0, w2
    ret
.endif
