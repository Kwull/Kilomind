// uncm.S - the unpacker in front of the program packed by tools/cmpack.c.
//
// The firmware loads this file and starts it like any program. It unpacks the
// real program 512 KB further up and jumps there. Every bit is predicted by a
// set of models (which bytes each one looks at is in the packed data), their
// predictions are mixed, and a range coder turns the prediction and the
// packed bits into the bit. tools/cmpack.c describes the method and does the
// same steps in C (function check); the two must match bit for bit.
//
// Nothing here needs a stack.
// Working memory, from 2 MB above the start:
.equ SQ,      0x0000                    // squash: 4095 16-bit entries, x = -2047..2047
.equ ST,      0x2000                    // stretch: 4096 16-bit entries
.equ WT,      0x4000                    // mixer weights: 32 sets of 16
.equ STV,     0x5000                    // this bit's inputs
.equ PTR,     0x6000                    // and the cells they came from
.equ HS,      0x7000                    // per model: hash of its context for this byte
.equ WHERE,   0x10000                   // match model: where a 4-byte context was seen last
.equ CELLS,   0x100000                  // 512 KB per model
.equ MCELL,   0x900000                  // cells of the match model
.equ XMAX,    2047
.equ NLIMIT,  6

    .include "packed.inc"               // UNPACKED_SIZE

    .arch   armv8.2-a+crc
    .text
    .globl  _start
_start:
    mov     x20, x0
    ic      iallu                       // instruction cache on while we work: the loop below runs
    mrs     x0, sctlr_el2               // 150,000 times. Data stays uncached (the MMU is off).
    orr     x0, x0, #0x1000
    msr     sctlr_el2, x0
    isb
    adr     x19, _start
    add     x9, x19, #0x200, lsl #12    // working memory
    add     x19, x19, #0x80, lsl #12    // where the program goes
    str     xzr, [x19, #-8]             // the models look up to 8 bytes back
    mov     x13, x19
    mov     w14, #UNPACKED_SIZE & 0xffff
    movk    w14, #UNPACKED_SIZE >> 16, lsl #16
    add     x14, x13, x14

    // squash(x) = 4096 / (1 + e^(-x/256)); e^(x/256) by repeated multiplication, 32.32 bits
    movz    x0, #1, lsl #32
    movz    x1, #0xfa83                 // e^(1/256)
    movk    x1, #0x00ff, lsl #16
    movk    x1, #1, lsl #32
    mov     x2, #0
    add     x3, x9, #2 * XMAX           // entry for x = 0
1:  lsr     x4, x0, #12
    add     x4, x4, #0x100000
    movz    x5, #1, lsl #32
    udiv    x5, x5, x4                  // 4096 / (1 + e^(x/256))
    neg     x7, x2
    strh    w5, [x3, x7, lsl #1]
    mov     w8, #4096
    sub     w8, w8, w5
    strh    w8, [x3, x2, lsl #1]
    umulh   x4, x0, x1
    mul     x0, x0, x1
    extr    x0, x4, x0, #32
    add     x2, x2, #1
    cmp     x2, #XMAX
    b.ls    1b
    mov     w2, #0                      // stretch: the inverse table
    mov     x4, #-XMAX
    add     x29, x9, #ST                // x29 stays the stretch table
2:  ldrsh   w6, [x3, x4, lsl #1]
3:  cmp     w2, w6
    b.hi    4f
    strh    w4, [x29, x2, lsl #1]
    add     w2, w2, #1
    b       3b
4:  add     x4, x4, #1
    cmp     x4, #XMAX
    b.le    2b

    add     x0, x9, #WT                 // weights start at 0.3
    mov     w1, #19660
    mov     w2, #512
5:  str     w1, [x0], #4
    subs    w2, w2, #1
    b.ne    5b
    add     x0, x9, #WHERE              // nothing seen yet
    add     x1, x9, #CELLS
6:  str     xzr, [x0], #8
    cmp     x0, x1
    b.lo    6b
    add     x1, x9, #MCELL              // every cell: probability one half, count 0
    add     x1, x1, #256
    mov     x2, #0x8000800080008000
7:  str     x2, [x0], #8
    cmp     x0, x1
    b.lo    7b

    add     x30, x9, #HS                // x30 stays the table of context hashes (nothing is called here)
    adr     x21, packed
    ldrb    w22, [x21], #1              // number of models; their masks follow
    add     x10, x21, x22
    mov     w11, #4                     // range coder: the first four bytes, one at a time
8:  ldrb    w0, [x10], #1               // (with the MMU off, memory is "device" memory and
    orr     w12, w0, w12, lsl #8        // an unaligned word access would fault)
    subs    w11, w11, #1
    b.ne    8b
    mov     w11, #-1
    mov     w24, #0                     // length of the current match

byte:
    cmp     x13, x14
    b.hs    done
    sub     x15, x13, x19               // number of this byte
    and     w25, w15, #3
    cbz     w24, 1f                     // match model: did it predict the last byte?
    ldrb    w0, [x23]
    ldurb   w1, [x13, #-1]
    cmp     w0, w1
    b.ne    0f
    add     x23, x23, #1
    cmp     w24, #63
    cinc    w24, w24, lo
    b       1f
0:  mov     w24, #0
1:  cmp     x15, #4
    b.lo    2f
    mov     w28, #0                     // the last 4 bytes: seen before?
    sub     x1, x13, #4
11: ldrb    w0, [x1], #1
    crc32b  w28, w28, w0
    cmp     x1, x13
    b.lo    11b
    and     w28, w28, #0xffff
    cbnz    w24, 2f
    add     x0, x9, #WHERE
    ldr     w1, [x0, x28, lsl #2]
    cbz     w1, 2f
    add     x23, x19, x1
    mov     w24, #1
2:  mov     w4, #0                      // every model: hash of the bytes it looks at
3:  cmp     w4, w22
    b.hs    5f
    ldrb    w5, [x21, x4]
    mov     w6, #0
    crc32b  w6, w6, w5
    crc32b  w6, w6, w25
    mov     x7, x13
4:  ldrb    w8, [x7, #-1]!
    tbz     w5, #0, 41f
    crc32b  w6, w6, w8
41: lsr     w5, w5, #1
    cbnz    w5, 4b
    str     w6, [x30, x4, lsl #2]
    add     w4, w4, #1
    b       3b
5:  mov     w26, #1                     // bits of this byte so far, with a leading 1
    mov     w27, #7

bitloop:
    add     w0, w25, w27, lsl #2        // weight set: by bit number and place in the instruction
    add     x16, x9, #WT
    add     x16, x16, x0, lsl #6
    add     x17, x9, #STV
    add     x18, x9, #PTR
    mov     w1, #0                      // input 0: the match model
    mov     x2, #0
    cbz     w24, 6f
    ldrb    w3, [x23]
    orr     w4, w3, #256
    add     w5, w27, #1
    lsr     w4, w4, w5
    cmp     w4, w26
    b.ne    6f                          // its byte has already gone wrong
    lsr     w3, w3, w27
    and     w3, w3, #1
    add     w3, w3, w24, lsl #1
    add     x2, x9, #MCELL
    add     x2, x2, x3, lsl #1
    ldrh    w1, [x2]
    lsr     w1, w1, #4
    ldrsh   w1, [x29, x1, lsl #1]
6:  str     w1, [x17]
    str     x2, [x18]
    ldr     w5, [x16]
    smull   x8, w5, w1                  // weighted sum of the inputs
    mov     x4, #0
7:  cmp     w4, w22
    b.hs    8f
    ldr     w6, [x30, x4, lsl #2]
    crc32b  w6, w6, w26
    and     w6, w6, #0x3ffff
    add     x2, x9, #CELLS
    add     x2, x2, x4, lsl #19
    add     x2, x2, x6, lsl #1
    ldrh    w1, [x2]
    lsr     w1, w1, #4
    ldrsh   w1, [x29, x1, lsl #1]
    add     x4, x4, #1
    str     w1, [x17, x4, lsl #2]
    str     x2, [x18, x4, lsl #3]
    ldr     w5, [x16, x4, lsl #2]
    smaddl  x8, w5, w1, x8
    b       7b
8:  asr     x8, x8, #16
    mov     x0, #XMAX
    cmp     x8, x0
    csel    x8, x8, x0, lt
    cmn     x8, x0
    csneg   x8, x8, x0, gt
    add     x0, x9, #2 * XMAX
    ldrsh   w7, [x0, x8, lsl #1]        // chance of a 1, out of 4096
    mov     w0, #4096                   // range coder
    sub     w0, w0, w7
    lsr     w1, w11, #12
    mul     w1, w1, w0
    cmp     w12, w1
    b.hs    9f
    mov     w11, w1
    mov     w6, #0
    b       10f
9:  sub     w12, w12, w1
    sub     w11, w11, w1
    mov     w6, #1
10: tst     w11, #0xff000000
    b.ne    11f
    lsl     w11, w11, #8
    ldrb    w0, [x10], #1
    orr     w12, w0, w12, lsl #8
    b       10b
11: lsl     w0, w6, #12                 // learn: weights, then the cells
    sub     w7, w0, w7
    mov     x4, #0
12: ldr     w1, [x17, x4, lsl #2]
    mul     w1, w1, w7
    asr     w1, w1, #11
    ldr     w5, [x16, x4, lsl #2]
    add     w5, w5, w1
    str     w5, [x16, x4, lsl #2]
    ldr     x2, [x18, x4, lsl #3]
    cbz     x2, 13f
    ldrh    w0, [x2]
    lsr     w1, w0, #4                  // probability
    and     w0, w0, #15                 // count
    neg     w3, w1
    mov     w5, #4095
    sub     w5, w5, w1
    cmp     w6, #0
    csel    w3, w5, w3, ne
    lsl     w3, w3, #1
    lsl     w5, w0, #1
    add     w5, w5, #3
    sdiv    w3, w3, w5
    add     w1, w1, w3
    cmp     w0, #NLIMIT
    cinc    w0, w0, lo
    orr     w0, w0, w1, lsl #4
    strh    w0, [x2]
13: add     x4, x4, #1
    cmp     w4, w22
    b.ls    12b
    add     w26, w6, w26, lsl #1
    subs    w27, w27, #1
    b.pl    bitloop
    strb    w26, [x13], #1
    cmp     x15, #4                     // x15 is still the number of this byte
    b.lo    byte
    add     x0, x9, #WHERE
    str     w15, [x0, x28, lsl #2]
    b       byte

done:
    mov     x1, x19                     // calls were stored with the target's word number:
    mov     w2, #0                      // turn them back into distances
1:  ldr     w3, [x1]
    rev     w3, w3                      // words were stored highest byte first
    lsr     w4, w3, #26
    cmp     w4, #0x25
    b.ne    2f
    sub     w4, w3, w2
    bfxil   w3, w4, #0, #26
2:  str     w3, [x1]
    add     x1, x1, #4
    add     w2, w2, #1
    cmp     x1, x14
    b.lo    1b
    ic      iallu
    isb
    adr     x21, _start                 // tell the program where its file is and how long
    adr     x22, packed_end
    sub     x22, x22, x21
    mov     w23, #0x4d4b
    mov     x0, x20
    br      x19

packed:
    .incbin "packed.bin"
.ifdef PAD
    .fill   PAD, 1, 0x2e                // filler up to a chosen file size (see PADTO in the Makefile)
.endif
packed_end:
