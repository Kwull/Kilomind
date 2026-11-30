// load.inc - read the model file from the SD card into RAM.
//
// The model starts at a fixed block of the card (see tools/mkimage.py). Data
// is read up to 16 MB at a time: the SD controller writes each piece into
// scratch RAM by DMA, from where it is copied to its final place. Controllers
// without DMA (some emulators) are read by PIO.
//
// Only the shared part of the model is read before the chat starts. The
// experts, which are most of the file, are read when a token first needs them
// and, while the program waits for a key, in file order in the background.
// The shared part and every expert have their own CRC-32.

.equ MODEL_LBA,     TEST_LBA            // first block of the model on the card
.equ LOAD_CHUNK,    0x8000              // blocks per request (16 MB)
.equ LOAD_PIO,      BOUNCE_PA           // scratch RAM used through the cache
.equ LOAD_DMA,      BOUNCE_PA + 0x01000000   // scratch RAM written by the controller

.ifdef SD_LEAN
.equ sd_ready, sd_init
.else
// sd_ready: make the card readable. First with the card and controller as the
// firmware left them, then with our own card start. Returns w0 = 0 if block 0
// can be read and ends with the boot signature.
sd_ready:
    stp     x29, x30, [sp, #-32]!
    str     x19, [sp, #16]
    LDI     x9, SDHCI_BASE
    mov     w0, #-1
    str     w0, [x9, #SD_INTEN]
    str     wzr, [x9, #SD_SIGEN]
    mov     w19, #1
.ifdef SD_UHS
    mov     w19, #2                     // always our own card start: it sets the fast mode
    mov     w0, #2
    str     w0, [x28, #V_SDUHS]
    bl      sd_init
.endif
1:  str     w19, [x28, #V_SDMODE]
    mov     x0, #0
    mov     w1, #1
    LDI     x2, LOAD_PIO
    bl      sd_read_pio
    cbnz    w0, 2f
    LDI     x2, LOAD_PIO
    ldrh    w1, [x2, #510]
    LDI     w3, 0xaa55
    cmp     w1, w3
    b.eq    4f
2:
.ifdef SD_UHS
    bl      sd_slow                     // once more in the plain mode
    cbnz    w0, 1b
    mov     w0, #1
.else
    cmp     w19, #2                     // the second way failed too
    mov     w0, #1
    b.eq    3f
    mov     w19, #2
    bl      sd_recover
    bl      sd_init
    cbz     w0, 1b
    mov     w0, #1
.endif
4:  mov     w0, #0
3:  ldr     x19, [sp, #16]
    ldp     x29, x30, [sp], #32
    ret

.endif

// copy_crc: x0 = source, x1 = destination, x2 = bytes (multiple of 16),
// w3 = CRC so far. Returns w3. Clobbers x0-x2, x4, x5.
copy_crc:
1:  ldp     x4, x5, [x0], #16
.ifndef NOCRC
    crc32x  w3, w3, x4
    crc32x  w3, w3, x5
.endif
    stp     x4, x5, [x1], #16
    subs    x2, x2, #16
    b.ne    1b
    ret

// read_blocks: x0 = first block (counted from the start of the model),
// w1 = number of blocks (up to LOAD_CHUNK), w3 = CRC so far.
// Reads them into their place in RAM. Returns w0 = 0 if ok and w3 = the CRC
// continued over these blocks.
read_blocks:
    stp     x29, x30, [sp, #-48]!
    stp     x19, x20, [sp, #16]
    str     x21, [sp, #32]
    mov     x19, x0
    mov     w20, w1
    mov     w21, w3
    LDI     x0, MODEL_LBA
    add     x0, x0, x19
.ifndef SD_LEAN
    ldr     w2, [x28, #V_SDDMA]
    cbz     w2, 1f
.endif
    LDI     x2, LOAD_DMA
    bl      sd_read_dma
    cbnz    w0, 3f
    LDI     x0, LOAD_DMA                // Read it through the cache, which is many times faster
    add     x2, x0, x20, lsl #9         // than the uncached view; what the cache still holds of
    mov     x1, x0                      // this memory from the last piece is thrown away first.
11: dc      ivac, x1
    add     x1, x1, #64
    cmp     x1, x2
    b.lo    11b
    dsb     sy
.ifndef SD_LEAN
    b       2f
1:  LDI     x2, LOAD_PIO
    bl      sd_read_pio
    cbnz    w0, 3f
    LDI     x0, LOAD_PIO
.endif
2:  LDI     x1, MODEL_BASE
    add     x1, x1, x19, lsl #9
    lsl     x2, x20, #9
    mov     w3, w21
    bl      copy_crc
    mov     w0, #0
3:  ldr     x21, [sp, #32]
    ldp     x19, x20, [sp, #16]
    ldp     x29, x30, [sp], #48
    ret

.ifdef DEMO_MIN
// load_model (smallest build): reads the whole model before the chat starts: the
// shared part, then all experts, which lie behind a gap in one piece. No expert
// is fetched later, so there is no bookkeeping of what is in RAM. The map and the
// percentage show how far it is. Returns w0 = 0 if ok.
load_model:
    stp     x29, x30, [sp, #-64]!
    stp     x19, x20, [sp, #16]
    stp     x21, x22, [sp, #32]
    stp     x23, x24, [sp, #48]
    bl      sd_ready
    cbnz    w0, 9f
    mov     x0, #0                      // the first 4 KB: the header
    mov     w1, #8
    bl      read_blocks
    cbnz    w0, 9f
    LDI     x21, MODEL_BASE
    bl      model_info
    ldr     x19, [x21, #H_SHARED]
    lsr     x19, x19, #9                // end of the shared part, in blocks
    ldr     x0, [x21, #H_LAYERS]
    add     x0, x21, x0
    ldr     x22, [x0, #L_GATE + D_OFF]
    lsr     x22, x22, #9                // first block of the experts
    ldr     x24, [x21, #H_SIZE]
    add     x24, x24, #511
    lsr     x24, x24, #9                // end of the file
    sub     x23, x24, x22
    add     x23, x23, x19               // blocks to read in all
    mov     x20, #8
    mov     x21, #8                     // blocks read
1:  sub     x1, x19, x20
    mov     x0, #LOAD_CHUNK
    cmp     x1, x0
    csel    x1, x1, x0, lo
    mov     x0, x20
    add     x20, x20, x1
    add     x21, x21, x1
    bl      read_blocks
    cbnz    w0, 9f
    mov     x0, x21
    mov     x1, x23
    bl      load_show
    cmp     x20, x19
    b.lo    1b
    cmp     x19, x24                    // the shared part is in: now the experts
    mov     x20, x22
    mov     x19, x24
    b.ne    1b
    mov     w0, #0
9:  ldp     x23, x24, [sp, #48]
    ldp     x21, x22, [sp, #32]
    ldp     x19, x20, [sp, #16]
    ldp     x29, x30, [sp], #64
    ret
.else
// load_model: reads the shared part of the model (everything except the
// experts) into RAM at MODEL_BASE and checks its CRC. Returns w0 = 0 if ok;
// 1 = the card cannot be read, 2 = no model on the card, 3 = wrong checksum.
load_model:
    stp     x29, x30, [sp, #-64]!
    stp     x19, x20, [sp, #16]
    stp     x21, x22, [sp, #32]
    stp     x23, x24, [sp, #48]
    bl      sd_ready
    cbnz    w0, 9f
.ifndef SD_LEAN
    LDI     x9, SDHCI_BASE
    ldr     w0, [x9, #SD_CAPS]          // bit 19: the controller can do ADMA2
    ubfx    w0, w0, #19, #1
    str     w0, [x28, #V_SDDMA]
.endif
0:  mov     x0, #0                      // the first 4 KB: the header
    mov     w1, #8
    mov     w3, #0
    bl      read_blocks
    cbnz    w0, 8f
    LDI     x21, MODEL_BASE
    ldr     w0, [x21]
    LDI     w1, MODEL_MAGIC
    cmp     w0, w1
    mov     w0, #2
    b.ne    7f
    ldr     w0, [x21, #H_NLAYER]
    ldr     w1, [x21, #H_NEXP]
    mul     w0, w0, w1
    str     w0, [x28, #V_ETOTAL]
    bl      model_info                  // name and numbers into the header, the map's size
    ldr     x19, [x21, #H_SHARED]
    lsr     x19, x19, #9                // blocks of the shared part
    mov     x20, #8                     // blocks done
    mov     w22, #-1                    // CRC of everything behind the header
    mrs     x24, cntpct_el0
1:  sub     x23, x19, x20
    mov     x0, #LOAD_CHUNK
    cmp     x23, x0
    csel    x23, x23, x0, lo
    mov     x0, x20
    mov     w1, w23
    mov     w3, w22
    bl      read_blocks
    cbnz    w0, 8f
    mov     w22, w3
    add     x20, x20, x23
    mov     x0, x20                     // progress: a number at the top right, the map filling up
    mov     x1, x19
    bl      load_show
    cmp     x20, x19
    b.lo    1b
.ifndef NOCRC
    mvn     w22, w22
    ldr     w0, [x21, #16]
    cmp     w0, w22
    mov     w0, #3
    b.ne    7f
.endif
    mrs     x0, cntpct_el0              // time and speed
    sub     x0, x0, x24
    ldr     x1, [x28, #V_FRQ]
    lsr     x4, x19, #11
    mul     x4, x4, x1
    udiv    x2, x4, x0
    mov     x3, #10
    mul     x0, x0, x3
    udiv    x1, x0, x1                  // tenths of a second
    mov     x3, #100
    mul     x1, x1, x3
.ifdef SD_UHS
    ldr     w3, [x28, #V_SDFUNC]
    ldr     w4, [x28, #V_SDKHZ]
    mov     w0, #1000
    udiv    w4, w4, w0
    ldr     w5, [x28, #V_SDFAIL]
    ldr     w6, [x28, #V_SDTUNE]
    ldr     w7, [x28, #V_SDBASE]
    mov     w0, #1000
    udiv    w7, w7, w0
.endif
    adr     x0, s_loaded
    bl      kprintf
    mov     w0, #0
    b       9f
7:
.ifdef SD_UHS
    cmp     w0, #3                      // wrong checksum in a fast mode: once more in the plain one
    b.ne    9f
    bl      sd_slow
    cbnz    w0, 0b
    mov     w0, #3
.endif
    b       9f
8:
.ifdef SD_UHS
    bl      sd_slow
    cbnz    w0, 0b
.endif
    mov     w0, #1
9:  ldp     x23, x24, [sp, #48]
    ldp     x21, x22, [sp, #32]
    ldp     x19, x20, [sp, #16]
    ldp     x29, x30, [sp], #64
    ret

.endif

// load_show: x0 = blocks read, x1 = blocks to read. Percent in the big letters
// at the top right; the expert map fills with colour, column by column.
load_show:
    stp     x29, x30, [sp, #-48]!
    stp     x19, x20, [sp, #16]
    stp     x21, x22, [sp, #32]
    mov     x19, x0
    mov     x20, x1
    mov     w2, #999
    mul     x0, x0, x2
    udiv    x0, x0, x1
    LDI     w7, 0x20202025              // "%   "
    bl      show_num
    ldr     w21, [x28, #V_MFILL]
    ldr     w22, [x28, #V_MROWS]
    LDI     x0, MODEL_BASE
    ldr     w0, [x0, #H_NLAYER]
    mov     w1, #MAP_COLS
    cmp     w0, w1
    csel    w0, w0, w1, lo
    mul     w0, w0, w22
    mul     x0, x0, x19
    udiv    x19, x0, x20                // cells that should be lit now
    str     w19, [x28, #V_MFILL]
1:  cmp     w21, w19
    b.hs    2f
    udiv    w0, w21, w22                // column
    msub    w1, w0, w22, w21            // row: its colour runs from blue at the top to pink
    lsl     w2, w1, #4
    udiv    w2, w2, w22
    orr     w2, w2, #0x40               // "draw it lit whatever is in RAM"
    bl      map_cell
    add     w21, w21, #1
    b       1b
2:  ldp     x21, x22, [sp, #32]
    ldp     x19, x20, [sp, #16]
    ldp     x29, x30, [sp], #48
    ret

.ifndef DEMO_MIN
// load_expert: w0 = layer, w1 = expert. Makes sure that expert's matrices are
// in RAM: reads them from the card if they are not there yet and checks their
// CRC. A read error or a wrong checksum stops the program with a message.
load_expert:
    stp     x29, x30, [sp, #-80]!
    stp     x19, x20, [sp, #16]
    stp     x21, x22, [sp, #32]
    stp     x23, x24, [sp, #48]
    stp     x25, x26, [sp, #64]
    LDI     x19, MODEL_BASE
    ldr     w2, [x19, #H_NEXP]
    madd    w20, w0, w2, w1             // number of the expert in the whole model
    adr     x9, ebits
    lsr     w3, w20, #3
    ldrb    w4, [x9, x3]
    and     w5, w20, #7
    lsr     w4, w4, w5
    tbnz    w4, #0, 9f                  // already in RAM
    ldr     x21, [x19, #H_LAYERS]
    add     x21, x19, x21
    mov     w3, #LAYER_REC
    umaddl  x21, w0, w3, x21            // record of the layer
    ldr     x22, [x21, #L_STRIDE]       // step from one expert of the layer to the next
    ldr     x23, [x21, #L_GATE + D_OFF]
    mov     w1, w1
    madd    x23, x1, x22, x23           // where it is in the file
    ldr     x22, [x21, #L_ESIZE]        // its size in bytes
    lsr     x24, x23, #9                // first block
    add     x25, x23, x22
    add     x25, x25, #511
    lsr     x25, x25, #9                // block behind the last one
    mov     w26, #2                     // tries
1:  sub     x1, x25, x24
    mov     x0, #LOAD_CHUNK
    cmp     x1, x0
    csel    x1, x1, x0, lo
    mov     x0, x24
    add     x24, x24, x1
    mov     w3, #0
    bl      read_blocks
.ifdef LEAN
    cbnz    w0, 71f                     // (lean: no second try)
.else
    cbnz    w0, 7f
.endif
    cmp     x24, x25
    b.lo    1b
.ifdef NOCRC
    b       8f
.else
    add     x0, x19, x23                // checksum of exactly this expert
    mov     x1, x22
    bl      crc32
    ldr     x1, [x19, #H_ECRC]
    add     x1, x19, x1
    ldr     w1, [x1, x20, lsl #2]
    cmp     w0, w1
    b.eq    8f
.endif
.ifndef LEAN
7:  lsr     x24, x23, #9                // read error or wrong checksum: once more, then give up
    subs    w26, w26, #1
    b.ne    1b
.ifdef SD_UHS
    bl      sd_slow                     // a fast card mode that fails: go on in the plain one
    mov     w26, #2
    lsr     x24, x23, #9
    cbnz    w0, 1b
.endif
.endif
71:
    mov     w1, w20
.ifndef LEAN
    ldr     w2, [x28, #V_SDERR]
.endif
    adr     x0, s_experr
    bl      kprintf
    b       halt
8:  adr     x9, ebits                   // mark it as present
    lsr     w3, w20, #3
    ldrb    w4, [x9, x3]
    and     w5, w20, #7
    mov     w6, #1
    lsl     w6, w6, w5
    orr     w4, w4, w6
    strb    w4, [x9, x3]
    ldr     w0, [x28, #V_ELOADED]
    add     w0, w0, #1
    str     w0, [x28, #V_ELOADED]
    ldr     w2, [x19, #H_NEXP]          // its cell in the map turns from "on the card" to "in RAM"
    udiv    w0, w20, w2
    msub    w1, w0, w2, w20
    adr     x4, mapbuf
    add     x4, x4, x0, lsl #7
    ldrb    w2, [x4, x1]
    bl      map_cell
9:  ldp     x25, x26, [sp, #64]
    ldp     x23, x24, [sp, #48]
    ldp     x21, x22, [sp, #32]
    ldp     x19, x20, [sp, #16]
    ldp     x29, x30, [sp], #80
    ret

// load_idle: called while the program waits for a key. Fetches one more
// expert that is not in RAM yet, in file order: the first expert of every
// layer, then the second of every layer, and so on. The converter puts a
// layer's most used experts first. Does nothing once all are there.
load_idle:
    ldr     w2, [x28, #V_BGCUR]
    ldr     w3, [x28, #V_ETOTAL]
    cmp     w2, w3
    b.hs    1f
    add     w0, w2, #1
    str     w0, [x28, #V_BGCUR]
    LDI     x4, MODEL_BASE
    ldr     w4, [x4, #H_NLAYER]
    udiv    w1, w2, w4                  // expert
    msub    w0, w1, w4, w2              // layer
    b       load_expert
1:  ret

.ifdef SD_UHS
s_loaded:   .asciz "loaded in %t s, %d MB/s, mode %d, %d MHz (%d/%x/%d)\n"
.else
s_loaded:   .asciz "loaded in %t s, %d MB/s\n"
.endif
.ifdef LEAN
s_experr:   .asciz "\nE05 %d\n"
.else
s_experr:   .asciz "\nE05 expert %d, SD %x\n"
.endif
    .balign 4
.endif
