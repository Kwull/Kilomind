// con.inc - text console on the firmware framebuffer, and formatted output.
//
// The screen is a grid of 8x16 font cells, each drawn `scale` times larger.
// A copy of the text is kept in textbuf, one byte per cell (bit 7 = highlight
// colour). Scrolling moves the text copy and redraws, so the framebuffer is
// never read back.

.ifndef MARGIN_X
.equ MARGIN_X, 28                       // pixels left unused at the left and right edge
.equ MARGIN_Y, 24                       // and at the top and bottom
.endif
// FONT8 (build option): glyphs of 8 x 8 dots (font8.inc) in place of 8 x 16.
// FONT8 = 1: every dot twice as high, so the letters keep their size.
// FONT8 = 2: square dots, letters half as high, twice the text rows.
.ifdef FONT8
.equ GLYPH_SH, 3                        // log2 of the rows in a glyph
.if FONT8 == 2
.equ CELL_SH, 3                         // log2 of the cell height in font dots
.else
.equ CELL_SH, 4
.endif
.else
.equ GLYPH_SH, 4
.equ CELL_SH, 4
.endif
.equ DOT_SH, CELL_SH - GLYPH_SH         // log2 of the height of a glyph dot, in units of the scale

.ifndef MARGIN_R
.equ MARGIN_R, MARGIN_X                  // the right edge can have its own
.endif

// con_init: set up the grid and clear the screen. Needs V_FBPA, V_W, V_H,
// V_PITCH and V_BPP, and the MMU on (the framebuffer is used through the uncached view).
// Clobbers x0-x9.
con_init:
    ldr     x0, [x28, #V_FBPA]
    cbz     x0, 2f
    ldr     w1, [x28, #V_W]
    add     w3, w1, #320
    mov     w2, #960
    udiv    w3, w3, w2                  // scale: 2 from 1600 pixels of width, 4 from 3520
.ifdef SMALL_TEXT_ON_LOW_SCREENS
    ldr     w2, [x28, #V_H]             // the probe's report needs about 30 rows: on a screen
    cmp     w2, #1000                   // lower than 1000 pixels it uses the small font
    csinc   w3, w3, wzr, hs
.endif
    cmp     w3, #0
    csinc   w3, w3, wzr, ne             // at least 1
    str     w3, [x28, #V_SCALE]
    ldr     w1, [x28, #V_H]
    mov     w9, #0xff000000             // background: black, opaque
    ldr     w6, [x28, #V_BPP]
    cmp     w6, #2
    csel    w9, wzr, w9, eq
    LDI     x6, NC_ALIAS
    add     x0, x0, x6
    ldr     w7, [x28, #V_PITCH]
    umull   x7, w7, w1                  // bytes in the framebuffer
    mov     x8, x0
    add     x7, x0, x7
1:  str     w9, [x8], #4
    cmp     x8, x7
    b.lo    1b
    ldr     w7, [x28, #V_PITCH]         // Everything is drawn inside a margin: the edges of the
    mov     w2, #MARGIN_Y               // owner's screen are behind the bezel of its case. From here
    umaddl  x0, w7, w2, x0              // on "the screen" is the part inside.
    ldr     w6, [x28, #V_BPP]
    mov     w2, #MARGIN_X
    umaddl  x0, w6, w2, x0
    ldr     w1, [x28, #V_W]
    sub     w1, w1, #MARGIN_X + MARGIN_R
    str     w1, [x28, #V_W]
    lsl     w4, w3, #3
    udiv    w5, w1, w4
    str     w5, [x28, #V_COLS]
    ldr     w1, [x28, #V_H]
    sub     w1, w1, #2 * MARGIN_Y
    str     w1, [x28, #V_H]
    lsl     w4, w3, #CELL_SH
    udiv    w5, w1, w4
    str     w5, [x28, #V_ROWS]
    str     x0, [x28, #V_FB]            // the console is live from here
2:  ret

// draw_cell: w0 = column, w1 = row, w2 = cell byte. Clobbers x0-x17.
// Every glyph gets a colour run from top to bottom (three numbers per palette:
// top colour, step per glyph row), and when a font pixel is more than one screen
// pixel high its last line is dimmed, which gives the scan lines of a tube.
// Cell byte 127 is a solid block (the cursor).
draw_cell:
    ldr     x9, [x28, #V_FB]
    ldr     w10, [x28, #V_PITCH]
    ldr     w11, [x28, #V_SCALE]
    lsl     w3, w11, #CELL_SH           // cell height in pixels
    mul     w3, w3, w1
    umull   x3, w3, w10
    add     x9, x9, x3
    ldr     w16, [x28, #V_BPP]
    lsl     w3, w11, #3                 // cell width in bytes: 8 pixels * scale * bytes per pixel
    mul     w3, w3, w16
    umull   x3, w3, w0
    add     x9, x9, x3                  // top left pixel of the cell
    mov     w3, #24                     // header letters: a colour wave that runs through them,
    mul     w17, w0, w3                 // a little later in every column
    ldr     w3, [x28, #V_PHASE]
    add     w17, w17, w3
    orr     w17, w17, #0x100
    ldr     w0, [x28, #V_PAL]           // palette: 0 text, 1 the user's text, 2 the header
    cmp     w0, #2
    csel    w17, w17, wzr, eq
    tst     w2, #0x80
    cinc    w0, w0, ne
    adr     x12, palette
    add     x12, x12, x0, lsl #3
    ldp     w12, w13, [x12]             // top colour, step
    and     w2, w2, #0x7f
    subs    w2, w2, #32
    csel    w2, wzr, w2, lo             // empty cells and control codes show as a space
    cmp     w2, #95
    cset    w1, eq                      // the block
    csel    w2, wzr, w2, hs
    adr     x14, font
    add     x14, x14, x2, lsl #GLYPH_SH
    mov     w2, w17                     // 0, or where the wave is in this column
    mov     w4, #0                      // row of the glyph
1:  ldrb    w5, [x14], #1
    cmp     w1, #0
    csinv   w5, w5, wzr, eq
.ifdef FONT8
    lsl     w3, w4, #4 - GLYPH_SH
    msub    w0, w3, w13, w12            // colour of this glyph row
    cbz     w2, 12f
    add     w0, w2, w3, lsl #3          // header: red rises and falls along the wave,
.else
    msub    w0, w4, w13, w12            // colour of this glyph row
    cbz     w2, 12f
    add     w0, w2, w4, lsl #3          // header: red rises and falls along the wave,
.endif
    mvn     w3, w0                      // between blue and pink
    tst     w0, #0x80
    csel    w0, w0, w3, eq
    and     w0, w0, #0x7f
    lsl     w0, w0, #17
    orr     w0, w0, #0xff
    orr     w0, w0, #0x6000
12:
.if DOT_SH
    lsl     w6, w11, #DOT_SH            // repeat each row `scale` times (twice that for a high dot)
.else
    mov     w6, w11                     // repeat each row `scale` times
.endif
2:  mov     w15, w0
    cmp     w6, #1                      // last screen line of a font pixel: three quarters as bright
    ccmp    w11, #1, #0, eq
    b.ls    21f
    lsr     w17, w0, #2
    and     w17, w17, #0x3f3f3f3f
    sub     w15, w0, w17
21: tbz     w16, #1, 22f
    ubfx    w17, w15, #19, #5           // 16-bit pixel: 5 bits red, 6 green, 5 blue
    ubfx    w3, w15, #10, #6
    ubfx    w15, w15, #3, #5
    orr     w15, w15, w3, lsl #5
    orr     w15, w15, w17, lsl #11
    b       23f
22: orr     w15, w15, #0xff000000
23: mov     x7, x9
    mov     w8, #0x80
3:  tst     w5, w8
    csel    w17, w15, wzr, ne
    ccmp    w16, #4, #0, eq             // background: black, opaque where there is an alpha byte
    b.ne    31f
    mov     w17, #0xff000000
31: mov     w3, w11                     // repeat each pixel `scale` times
4:  tbnz    w16, #1, 5f
    str     w17, [x7], #4               // 32-bit pixel
    b       6f
5:  strh    w17, [x7], #2               // 16-bit pixel
6:  subs    w3, w3, #1
    b.ne    4b
    lsr     w8, w8, #1
    cbnz    w8, 3b
    add     x9, x9, x10
    subs    w6, w6, #1
    b.ne    2b
    add     w4, w4, #1
    cmp     w4, #1 << GLYPH_SH
    b.lo    1b
    ret

// The colour runs. A step is subtracted once per glyph row, 15 times in all, and
// is chosen so that no colour channel goes below zero.
palette:
    .word   0x70f4ff, 0x020700          // text: ice blue down to deep blue
    .word   0xfff088, 0x000606          // the user's text: yellow down to orange
    .word   0, 0                        // header: computed
    .word   0x5a6ca6, 0                 // labels: of the expert map, model numbers, footer
    .word   0xa8c4ff, 0x030500          // the model's name in the header

// cursor: w0 = cell byte to show at the cursor position (127 = block, 32 = nothing).
// It is drawn, not stored, so the next character simply replaces it.
cursor:
    ldr     x9, [x28, #V_FB]
    cbz     x9, 1f
    mov     w2, w0
    ldr     w0, [x28, #V_CX]
    ldr     w1, [x28, #V_CY]
    b       draw_cell
1:  ret

// big_text: x0 = text, w1 = column counted in big cells, x2 = 8 bytes that
// remember what is on screen there (only characters that differ are drawn).
// Letters twice the normal size, in the header at the top of the screen.
big_text:
    stp     x29, x30, [sp, #-48]!
    stp     x19, x20, [sp, #16]
    stp     x21, x22, [sp, #32]
    ldr     x9, [x28, #V_FB]
    cbz     x9, 3f
    mov     x19, x0
    mov     w21, w1
    mov     x22, x2
    ldr     w20, [x28, #V_SCALE]
    lsl     w0, w20, #1
    str     w0, [x28, #V_SCALE]
    mov     w0, #2
    str     w0, [x28, #V_PAL]
1:  ldrb    w2, [x19], #1
    cbz     w2, 2f
    ldrb    w0, [x22]
    strb    w2, [x22], #1
    cmp     w0, w2
    b.eq    11f
    mov     w0, w21
    mov     w1, #0
    bl      draw_cell
11: add     w21, w21, #1
    b       1b
2:  str     w20, [x28, #V_SCALE]
    str     wzr, [x28, #V_PAL]
3:  ldp     x21, x22, [sp, #32]
    ldp     x19, x20, [sp, #16]
    ldp     x29, x30, [sp], #48
    ret

// logo: the name at the top left. The three text rows it stands in become a
// header that does not scroll.
logo:
    ldr     w0, [x28, #V_MAPX]          // the first time: room for the expert map at the right
    cbnz    w0, 2f                      // (480 x 512 pixels, 28 from the edge, below the header).
    ldr     w1, [x28, #V_W]             // The text area ends 8 pixels before it.
    subs    w1, w1, #480
    cmp     w1, #500
    b.lt    2f                          // screen too narrow: no map
    str     w1, [x28, #V_MAPX]
    ldr     w2, [x28, #V_SCALE]
    lsl     w3, w2, #CELL_SH + 1
    add     w3, w3, w2, lsl #CELL_SH    // 3 text rows of header
    str     w3, [x28, #V_MAPY]
    sub     w1, w1, #32                 // the text ends two letters before the map
    lsl     w2, w2, #3
    udiv    w1, w1, w2
    str     w1, [x28, #V_COLS]
2:  stp     xzr, xzr, [x28, #V_SHADOW]  // draw all of it, also when it is there already
    mov     w0, #3
    ldr     w1, [x28, #V_TOP]
    str     w0, [x28, #V_TOP]
    cbnz    w1, 1f                      // the first time: the text starts below the header
    str     w0, [x28, #V_CY]
1:
    adr     x0, s_logo
    mov     w1, #0
    add     x2, x28, #V_SHADOW
    b       big_text
s_logo: .asciz "10KILOMIND"
    .balign 4

// show_rate: w0 = tokens per second in tenths. Shows it at the top right.
// show_num: the same with other letters behind the number (w7 = four of them).
show_rate:
    LDI     w7, 0x732f7420              // " t/s"
show_num:
    sub     sp, sp, #16
    mov     w1, #10
    udiv    w2, w0, w1
    msub    w3, w2, w1, w0              // tenths
    udiv    w4, w2, w1
    msub    w5, w4, w1, w2              // ones
    udiv    w6, w4, w1
    msub    w4, w6, w1, w4              // tens
    add     w3, w3, #'0'
    add     w5, w5, #'0'
    add     w4, w4, #'0'
    cmp     w4, #'0'
    mov     w6, #' '
    csel    w4, w6, w4, eq
    strb    w4, [sp]
    strb    w5, [sp, #1]
    mov     w4, #'.'
    strb    w4, [sp, #2]
    strb    w3, [sp, #3]
    str     w7, [sp, #4]
    strb    wzr, [sp, #8]
    ldr     w1, [x28, #V_W]             // right-aligned on the whole screen
    ldr     w2, [x28, #V_SCALE]
    lsl     w2, w2, #4
    udiv    w1, w1, w2
    sub     w1, w1, #8
    mov     x0, sp
    add     x2, x28, #V_SHADOW + 16
    stp     x29, x30, [sp, #-16]!
    add     x0, sp, #16
    bl      big_text
    ldp     x29, x30, [sp], #16
    add     sp, sp, #16
    ret

// say_at: kprintf (x0 = format, x1.. = values) in a label colour at column w9,
// row w10, anywhere on the screen. The text cursor stays where it is.
say_at:
    stp     x29, x30, [sp, #-48]!
    stp     x19, x20, [sp, #16]
    str     x21, [sp, #32]
    ldr     w19, [x28, #V_CX]
    ldr     w20, [x28, #V_CY]
    ldr     w21, [x28, #V_COLS]
    str     w9, [x28, #V_CX]
    str     w10, [x28, #V_CY]
    mov     w9, #255                    // no line wrap
    str     w9, [x28, #V_COLS]
    mov     w9, #3
    str     w9, [x28, #V_PAL]
    bl      kprintf
.ifndef NOUART
    mov     w0, #13
    bl      uart_putc
    mov     w0, #10
    bl      uart_putc
.endif
    str     wzr, [x28, #V_PAL]
    str     w19, [x28, #V_CX]
    str     w20, [x28, #V_CY]
    str     w21, [x28, #V_COLS]
    ldr     x21, [sp, #32]
    ldp     x19, x20, [sp, #16]
    ldp     x29, x30, [sp], #48
    ret

// con_redraw: draw every cell from the text copy.
con_redraw:
    stp     x29, x30, [sp, #-48]!
    stp     x19, x20, [sp, #16]
    str     x21, [sp, #32]
    adr     x21, textbuf
    ldr     w20, [x28, #V_TOP]          // the header rows are not text
    ldr     w3, [x28, #V_COLS]
    madd    x21, x20, x3, x21
1:  mov     w19, #0
2:  ldrb    w2, [x21], #1
    mov     w0, w19
    mov     w1, w20
    bl      draw_cell
    add     w19, w19, #1
    ldr     w3, [x28, #V_COLS]
    cmp     w19, w3
    b.lo    2b
    add     w20, w20, #1
    ldr     w3, [x28, #V_ROWS]
    cmp     w20, w3
    b.lo    1b
    ldr     x21, [sp, #32]
    ldp     x19, x20, [sp, #16]
    ldp     x29, x30, [sp], #48
    ret

// con_putc: w0 = character. Handles newline, carriage return and backspace.
// Keeps x19 and up.
con_putc:
    ldr     x9, [x28, #V_FB]
    cbz     x9, 9f
    stp     x29, x30, [sp, #-32]!
    stp     x19, x20, [sp, #16]
    ldr     w19, [x28, #V_CX]
    ldr     w20, [x28, #V_CY]
    cmp     w0, #10
    b.eq    3f
    cmp     w0, #13
    b.eq    5f
    cmp     w0, #8
    b.eq    6f
    cmp     w0, #32
    b.lo    8f
    ldr     w1, [x28, #V_ATTR]
    orr     w2, w0, w1
    bl      1f
    add     w19, w19, #1
    ldr     w1, [x28, #V_COLS]
    cmp     w19, w1
    b.lo    8f
3:  mov     w19, #0                     // new line
    add     w20, w20, #1
    ldr     w1, [x28, #V_ROWS]
    cmp     w20, w1
    b.lo    8f
    sub     w20, w1, #1                 // bottom reached: scroll one line
    adr     x0, textbuf
    ldr     w1, [x28, #V_COLS]
    ldr     w3, [x28, #V_TOP]
    madd    x0, x3, x1, x0
    sub     w3, w20, w3
    mul     w3, w3, w1                  // bytes that move up
    add     x4, x0, x1
    mov     x5, #0
4:  ldrb    w6, [x4, x5]
    strb    w6, [x0, x5]
    add     x5, x5, #1
    cmp     x5, x3
    b.lo    4b
    add     x7, x3, x1
7:  strb    wzr, [x0, x5]               // empty last line
    add     x5, x5, #1
    cmp     x5, x7
    b.lo    7b
    bl      con_redraw
    b       8f
5:  mov     w19, #0                     // carriage return
    b       8f
6:  cbz     w19, 8f                     // backspace
    sub     w19, w19, #1
    mov     w2, #32
    bl      1f
8:  str     w19, [x28, #V_CX]
    str     w20, [x28, #V_CY]
    ldp     x19, x20, [sp, #16]
    ldp     x29, x30, [sp], #32
9:  ret
1:  ldr     w4, [x28, #V_PAL]           // store w2 at (w19, w20) and draw it; labels outside
    cmp     w4, #3                      // the text area (say_at) are only drawn
    b.hs    11f
    adr     x3, textbuf
    ldr     w4, [x28, #V_COLS]
    madd    w4, w20, w4, w19
    strb    w2, [x3, x4]
11:
    mov     w0, w19
    mov     w1, w20
    b       draw_cell

// ---------------------------------------------------------------- output

// putc: w0 = character, to the UART and the screen. Keeps x19 and up.
.ifdef NOUART
.equ putc, con_putc
.else
putc:
    stp     x29, x30, [sp, #-32]!
    str     x19, [sp, #16]
    mov     w19, w0
    cmp     w0, #10
    b.ne    1f
    mov     w0, #13
    bl      uart_putc
    mov     w0, w19
1:  bl      uart_putc
    mov     w0, w19
    bl      con_putc
    ldr     x19, [sp, #16]
    ldp     x29, x30, [sp], #32
    ret
.endif

// puts: x0 = zero-terminated string.
puts:
    stp     x29, x30, [sp, #-32]!
    str     x19, [sp, #16]
    mov     x19, x0
1:  ldrb    w0, [x19], #1
    cbz     w0, 2f
    bl      putc
    b       1b
2:  ldr     x19, [sp, #16]
    ldp     x29, x30, [sp], #32
    ret

.ifndef LEAN
// put_hex: x0 = value, w1 = number of digits.
put_hex:
    stp     x29, x30, [sp, #-32]!
    stp     x19, x20, [sp, #16]
    mov     x19, x0
    lsl     w20, w1, #2
1:  sub     w20, w20, #4
    lsr     x0, x19, x20
    and     w0, w0, #15
    add     w1, w0, #'0'
    add     w2, w0, #('a' - 10)
    cmp     w0, #10
    csel    w0, w1, w2, lo
    bl      putc
    cbnz    w20, 1b
    ldp     x19, x20, [sp, #16]
    ldp     x29, x30, [sp], #32
    ret

.endif

// put_dec: x0 = unsigned value.
put_dec:
    stp     x29, x30, [sp, #-48]!
    str     x19, [sp, #16]
    add     x19, sp, #47                // digits are built backwards in the frame
    strb    wzr, [x19]
    mov     x2, #10
1:  udiv    x3, x0, x2
    msub    x4, x3, x2, x0
    add     w4, w4, #'0'
    strb    w4, [x19, #-1]!
    mov     x0, x3
    cbnz    x0, 1b
    mov     x0, x19
    bl      puts
    ldr     x19, [sp, #16]
    ldp     x29, x30, [sp], #48
    ret

// kprintf: x0 = format, x1..x7 = values.
//   %x  32-bit hex      %X  64-bit hex     %d  unsigned decimal
//   %t  thousandths shown as n.n (47250 -> 47.2)
//   %s  string          %c  character
kprintf:
    stp     x29, x30, [sp, #-112]!
    stp     x19, x20, [sp, #16]
    stp     x21, x22, [sp, #32]
    stp     x1, x2, [sp, #48]
    stp     x3, x4, [sp, #64]
    stp     x5, x6, [sp, #80]
    str     x7, [sp, #96]
    mov     x19, x0
    add     x20, sp, #48
1:  ldrb    w0, [x19], #1
    cbz     w0, 9f
    cmp     w0, #'%'
    b.eq    2f
    bl      putc
    b       1b
2:  ldrb    w21, [x19], #1
    ldr     x22, [x20], #8
    mov     x0, x22
.ifndef LEAN
    cmp     w21, #'x'
    b.eq    3f
    cmp     w21, #'X'
    b.eq    4f
.endif
    cmp     w21, #'d'
    b.eq    5f
    cmp     w21, #'t'
    b.eq    6f
    cmp     w21, #'s'
    b.eq    7f
    bl      putc                        // %c
    b       1b
.ifndef LEAN
3:  mov     w1, #8
    bl      put_hex
    b       1b
4:  mov     w1, #16
    bl      put_hex
    b       1b
.endif
5:  bl      put_dec
    b       1b
6:  mov     x1, #1000
    udiv    x0, x22, x1
    msub    x21, x0, x1, x22
    bl      put_dec
    mov     w0, #'.'
    bl      putc
    mov     x1, #100
    udiv    x0, x21, x1
    bl      put_dec
    b       1b
7:  bl      puts
    b       1b
9:  ldp     x21, x22, [sp, #32]
    ldp     x19, x20, [sp, #16]
    ldp     x29, x30, [sp], #112
    ret
