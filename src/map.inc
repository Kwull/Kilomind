// map.inc - the live expert map at the right of the screen.
//
// One small cell per expert: a column per layer (up to 48), a row per expert of
// the model (up to 128; the rows share 512 pixels of height, so a model with 80
// experts per layer gets higher cells). A cell is dark while its expert is still
// on the card and a little lighter once it is in RAM. When the engine uses an
// expert its cell lights up, pink if the expert was in RAM, orange if it had to
// be read from the card first, and then fades in 15 steps of about 80 ms. A
// grey bar above the map marks the layer being computed. While the shared part
// of the model loads, the map is the progress display (load_show).
// mapbuf holds one byte per cell: brightness 0..15, bit 7 = "came from the card".
// Nothing is reset between tokens, so experts used again and again stay bright.

.equ MAP_COLS,  48
.equ MAP_ROWS,  128
.equ MAP_DX,    10                      // cell pitch in pixels; a cell is 8 wide
.equ MAP_H,     512                     // height all rows share

// map_fill: w0 = x, w1 = y in pixels, w2 = height, w3 = colour (0xRRGGBB).
// Fills 8 pixels of width. Clobbers x0-x10, x16.
map_fill:
    ldr     x9, [x28, #V_FB]
    ldr     w10, [x28, #V_PITCH]
    ldr     w16, [x28, #V_BPP]
    umaddl  x9, w1, w10, x9
    umaddl  x9, w0, w16, x9
    orr     w4, w3, #0xff000000
    tbz     w16, #1, 2f
    ubfx    w4, w3, #19, #5             // 16-bit pixel: 5 bits red, 6 green, 5 blue
    ubfx    w5, w3, #10, #6
    ubfx    w3, w3, #3, #5
    orr     w3, w3, w5, lsl #5
    orr     w4, w3, w4, lsl #11
2:  mov     x5, x9
    mov     w6, #8
3:  tbnz    w16, #1, 4f
    str     w4, [x5], #4
    b       5f
4:  strh    w4, [x5], #2
5:  subs    w6, w6, #1
    b.ne    3b
    add     x9, x9, x10
    subs    w2, w2, #1
    b.ne    2b
    ret

// map_cell: w0 = layer, w1 = expert, w2 = the cell's byte (bit 6: draw it in
// its colour also when the expert is not in RAM). Draws the cell.
map_cell:
    adr     x5, map_pal                 // The colour runs from "empty" to a middle colour at
    ldr     w7, [x5], #4                // brightness 5 and from there to the fresh colour at 15,
    and     w4, w2, #15                 // each colour channel in a straight line.
.ifndef DEMO_MIN
    tbz     w2, #7, 1f
    add     x5, x5, #8
.endif
1:  mov     w6, #5
    cmp     w4, w6
    b.ls    11f
    sub     w4, w4, #5
    mov     w6, #10
    ldr     w7, [x5], #4                // from the middle colour
11: ldr     w5, [x5]                    // to
    mov     w3, #0
    mov     w8, #16
12: lsr     w9, w7, w8
    lsr     w10, w5, w8
    and     w9, w9, #0xff
    and     w10, w10, #0xff
    sub     w10, w10, w9
    mul     w10, w10, w4
    sdiv    w10, w10, w6
    add     w9, w9, w10
    orr     w3, w9, w3, lsl #8
    subs    w8, w8, #8
    b.pl    12b
.ifndef ALLRAM
    tbnz    w2, #6, 2f
    tst     w2, #15
    b.ne    2f
    LDI     x5, MODEL_BASE              // a resting cell: darker while the expert is on the card
    ldr     w5, [x5, #H_NEXP]
    madd    w5, w0, w5, w1
    adr     x6, ebits
    lsr     w7, w5, #3
    ldrb    w6, [x6, x7]
    and     w5, w5, #7
    lsr     w6, w6, w5
    tbnz    w6, #0, 2f
    LDI     w3, 0x090c18
2:
.endif
    ldr     w2, [x28, #V_MDY]
    mul     w1, w1, w2
    sub     w2, w2, #1
// in: w0 = column, w1 = pixels below the map's top, w2 = height, w3 = colour
map_at:
    ldr     w5, [x28, #V_MAPX]
    cbz     w5, 9f                      // no map on this screen
    mov     w6, #MAP_DX
    madd    w0, w0, w6, w5
    ldr     w5, [x28, #V_MAPY]
    add     w1, w5, w1
    b       map_fill
9:  ret

// map_mark: w0 = layer whose column gets the marker, -1 = no marker.
map_mark:
    ldr     w1, [x28, #V_MCOL]          // kept as layer + 1, 0 = none
    add     w2, w0, #1
    cmp     w1, w2
    b.eq    9f
    stp     x29, x30, [sp, #-32]!
    stp     x19, x20, [sp, #16]
    mov     w19, w2
    str     w2, [x28, #V_MCOL]
    mov     w3, #0                      // the old one goes
    subs    w0, w1, #1
    b.mi    1f
    bl      2f
1:  LDI     w3, 0xc8c8d2
    subs    w0, w19, #1
    b.mi    3f
    bl      2f
3:  ldp     x19, x20, [sp, #16]
    ldp     x29, x30, [sp], #32
    ret
2:  mov     w1, #-12                    // a bar 5 pixels high, 12 above the first row
    mov     w2, #5
    b       map_at
9:  ret

// map_hit: w0 = layer, w1 = expert, w2 = 1 if it was just read from the card.
map_hit:
    cmp     w0, #MAP_COLS
    b.hs    9f
    cmp     w1, #MAP_ROWS
    b.hs    9f
    stp     x29, x30, [sp, #-32]!
    stp     x19, x20, [sp, #16]
    mov     w19, w0
    mov     w20, w1
    mov     w3, #15
    orr     w3, w3, w2, lsl #7
    adr     x4, mapbuf
    add     x4, x4, x0, lsl #7
    strb    w3, [x4, x1]
    bl      map_mark
    adr     x4, mapbuf
    add     x4, x4, x19, lsl #7
    ldrb    w2, [x4, x20]
    mov     w0, w19
    mov     w1, w20
    bl      map_cell
    ldp     x19, x20, [sp, #16]
    ldp     x29, x30, [sp], #32
    ret
9:  ret

// map_tick: call often. About every 80 ms every lit cell gets one step darker.
map_tick:
    mrs     x0, cntpct_el0
    ldr     x1, [x28, #V_MNEXT]
    cmp     x0, x1
    b.lo    9f
    ldr     x1, [x28, #V_FRQ]
    mov     w2, #12
    udiv    x1, x1, x2
    add     x0, x0, x1
    str     x0, [x28, #V_MNEXT]
    stp     x29, x30, [sp, #-32]!
    stp     x19, x20, [sp, #16]
    adr     x19, mapbuf
    mov     w20, #0
1:  ldrb    w2, [x19, x20]
    tst     w2, #15
    b.eq    2f
    sub     w2, w2, #1
    tst     w2, #15
    csel    w2, wzr, w2, eq             // dark again: forget where it came from
    strb    w2, [x19, x20]
    lsr     w0, w20, #7
    and     w1, w20, #127
    bl      map_cell
2:  add     w20, w20, #1
    mov     w0, #MAP_COLS * MAP_ROWS
    cmp     w20, w0
    b.lo    1b
    ldp     x19, x20, [sp, #16]
    ldp     x29, x30, [sp], #32
    ret
9:  ret

// model_info: once the model's header is in RAM: its name and numbers into the
// header, right of the logo, and the map's rows from its number of experts.
model_info:
    stp     x29, x30, [sp, #-16]!
    mov     w0, #0x80
    str     w0, [x28, #V_ATTR]
    LDI     x8, MODEL_BASE
    add     x1, x8, #H_NAME
    adr     x0, s_info1
    mov     w9, #22
    mov     w10, #0
    bl      say_at
    str     wzr, [x28, #V_ATTR]
    LDI     x8, MODEL_BASE
    ldr     w1, [x8, #H_NLAYER]
    ldr     w2, [x8, #H_NEXP]
    ldr     w3, [x8, #H_NUSED]
.ifdef FORCE_EXPERTS
    mov     w3, #FORCE_EXPERTS
.endif
    ldr     w4, [x8, #H_NVOCAB]
    ldr     w5, [x8, #H_NCTX]
    mov     w0, #MAP_ROWS
    cmp     w2, w0
    csel    w0, w2, w0, lo
    str     w0, [x28, #V_MROWS]
    mov     w6, #MAP_H
    udiv    w6, w6, w0
    str     w6, [x28, #V_MDY]
    adr     x0, s_info2
    mov     w9, #22
    mov     w10, #1
    bl      say_at
    ldp     x29, x30, [sp], #16
    ret

// footer: the two lines at the bottom left: size of the program file, board and
// RAM. The text area ends one row above them.
footer:
    stp     x29, x30, [sp, #-16]!
    ldr     w10, [x28, #V_ROWS]
    sub     w10, w10, #2
    sub     w0, w10, #1
    str     w0, [x28, #V_ROWS]
    ldr     w1, [x28, #V_SELFN]
    adr     x0, s_foot1
    mov     w9, #0
    bl      say_at
    ldr     w10, [x28, #V_ROWS]
    add     w10, w10, #2
    ldr     w1, [x28, #V_RAMGB]
    adr     x0, s_foot2
    mov     w9, #0
    bl      say_at
    ldp     x29, x30, [sp], #16
    ret

// map_init: the grid for this model, every cell in its resting colour, and the
// lines under it.
map_init:
    stp     x29, x30, [sp, #-48]!
    stp     x19, x20, [sp, #16]
    stp     x21, x22, [sp, #32]
    ldr     w0, [x28, #V_MAPX]
    cbz     w0, 5f
    ldr     x9, [x28, #V_MODEL]
    ldr     w19, [x9, #H_NLAYER]
    ldr     w20, [x28, #V_MROWS]
    mov     w0, #MAP_COLS
    cmp     w19, w0
    csel    w19, w19, w0, lo
    mov     w21, #0
1:  mov     w22, #0
2:  mov     w0, w21
    mov     w1, w22
    mov     w2, #0
    bl      map_cell
    add     w22, w22, #1
    cmp     w22, w20
    b.lo    2b
    add     w21, w21, #1
    cmp     w21, w19
    b.lo    1b
    mov     w0, #3                      // the labels: plain text cells to the right of the text area
    str     w0, [x28, #V_PAL]
    adr     x19, s_map
    ldr     w21, [x28, #V_SCALE]
    ldr     w22, [x28, #V_MAPY]
    ldr     w0, [x28, #V_MDY]
    madd    w22, w20, w0, w22
    lsl     w0, w21, #4
    add     w22, w22, w0
    sub     w22, w22, #1
    udiv    w22, w22, w0                // first text row below the map
3:  ldr     w20, [x28, #V_MAPX]         // the labels start at the map's left edge
    lsl     w0, w21, #3
    udiv    w20, w20, w0
    add     w20, w20, #1
4:  ldrb    w2, [x19], #1
    cmp     w2, #10
    b.ls    41f
    mov     w0, w20
    mov     w1, w22
    bl      draw_cell
    add     w20, w20, #1
    b       4b
41: add     w22, w22, #1
    cbnz    w2, 3b
    str     wzr, [x28, #V_PAL]
5:  ldp     x21, x22, [sp, #32]
    ldp     x19, x20, [sp, #16]
    ldp     x29, x30, [sp], #48
    ret

.ifdef DEMO_MIN
s_map:  .asciz "pink = expert in use"
.else
.ifdef PRELOADED
s_map:  .asciz "layers ->   experts v\npink: used"
.else
.ifdef LEAN
s_map:  .asciz "pink RAM orange read dark SD"
.else
s_map:  .asciz "layers ->   experts v\npink RAM orange read dark SD"
.endif
.endif
.endif
s_info1:    .asciz "%s"
s_info2:    .asciz "%d layers, %d experts (%d/token), vocab %d, ctx %d"
s_foot1:    .asciz "%d bytes"
.ifdef VIRT
s_foot2:    .asciz "QEMU virt, %d GB RAM"
.else
.ifdef PI4
s_foot2:    .asciz "Raspberry Pi 4, %d GB RAM"
.else
s_foot2:    .asciz "Raspberry Pi 5, %d GB RAM"
.endif
.endif
    .balign 4

// colours of a cell: empty; in RAM: middle, fresh; read from the card: middle, fresh
map_pal:
    .word   0x16203a
    .word   0x2e4daa, 0xff5cd6
.ifndef DEMO_MIN
    .word   0x754821, 0xffb454
.endif
