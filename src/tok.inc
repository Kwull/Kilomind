// tok.inc - text to token numbers and back (byte-pair encoding, ASCII text).
//
// Text is first cut into pieces by the Qwen split rule, then each piece is
// merged pair by pair. The tables are in the model file:
//   byte table   token number of every single character
//   merge table  hash table (left, right) -> (rank, merged token); the pair
//                with the lowest rank is merged first
//   token table  the characters of every token, for output
// tools/ref.py has the same algorithm in Python (class Tokenizer).

.ifndef DEMO_SELF
// tok_class: w0 = character. Returns w0 = 0 letter, 1 digit, 2 blank (space,
// tab), 3 line end, 4 anything else. Clobbers w1.
tok_class:
    orr     w1, w0, #0x20
    sub     w1, w1, #'a'
    cmp     w1, #26
    b.lo    1f
    sub     w1, w0, #'0'
    cmp     w1, #10
    b.lo    2f
    cmp     w0, #10
    ccmp    w0, #13, #4, ne
    b.eq    4f
    cmp     w0, #32
    b.eq    3f
    sub     w1, w0, #9                  // tab, vertical tab, form feed
    cmp     w1, #5
    b.lo    3f
    mov     w0, #4
    ret
1:  mov     w0, #0
    ret
2:  mov     w0, #1
    ret
3:  mov     w0, #2
    ret
4:  mov     w0, #3
    ret

// tok_piece: x0 = start of the text that is left, x1 = its end (x0 < x1).
// Returns x0 = end of the first piece. The rule, in the order tried:
//   1. 's 't 'm 'd 're 've 'll
//   2. one optional character that is not a letter, digit or line end, then letters
//   3. one digit
//   4. an optional space, then other characters, then line ends
//   5. blanks and line ends up to the last line end
//   6. blanks, leaving the last one if text follows
//   7. blanks
// Clobbers x1-x7.
tok_piece:
    mov     x7, x30
    mov     x2, x0                      // p
    mov     x3, x1                      // end
    ldrb    w4, [x2]
    cmp     w4, #39                     // apostrophe
    b.ne    3f
    add     x5, x2, #1
    cmp     x5, x3
    b.hs    3f
    ldrb    w5, [x2, #1]
    orr     w5, w5, #0x20
    cmp     w5, #'s'
    b.eq    1f
    cmp     w5, #'t'
    b.eq    1f
    cmp     w5, #'m'
    b.eq    1f
    cmp     w5, #'d'
    b.eq    1f
    add     x6, x2, #2
    cmp     x6, x3
    b.hs    3f
    ldrb    w6, [x2, #2]
    orr     w6, w6, #0x20
    cmp     w5, #'r'
    b.eq    2f
    cmp     w5, #'v'
    b.eq    2f
    cmp     w5, #'l'
    b.ne    3f
    cmp     w6, #'l'
    b.eq    22f
    b       3f
2:  cmp     w6, #'e'
    b.ne    3f
22: add     x0, x2, #3
    br      x7
1:  add     x0, x2, #2
    br      x7

3:  mov     w0, w4                      // rule 2
    bl      tok_class
    mov     w5, w0                      // class of the first character
    mov     x6, x2
    cbz     w5, 5f
    cmp     w5, #1
    b.eq    6f                          // a digit: rule 3
    cmp     w5, #3
    b.eq    7f                          // a line end cannot start rule 2
    add     x6, x2, #1                  // blank or other: allowed in front of letters
    cmp     x6, x3
    b.hs    7f
    ldrb    w0, [x6]
    bl      tok_class
    cbnz    w0, 7f
5:  add     x6, x6, #1                  // x6 is on a letter: take all letters
    cmp     x6, x3
    b.hs    55f
    ldrb    w0, [x6]
    bl      tok_class
    cbz     w0, 5b
55: mov     x0, x6
    br      x7

6:  add     x0, x2, #1                  // rule 3
    br      x7

7:  mov     x6, x2                      // rule 4
    cmp     w4, #32
    b.ne    8f
    add     x0, x2, #1
    cmp     x0, x3
    b.hs    8f
    ldrb    w0, [x2, #1]
    bl      tok_class
    cmp     w0, #4
    b.ne    8f
    add     x6, x2, #1
8:  ldrb    w0, [x6]
    bl      tok_class
    cmp     w0, #4
    b.ne    11f
9:  add     x6, x6, #1                  // other characters
    cmp     x6, x3
    b.hs    10f
    ldrb    w0, [x6]
    bl      tok_class
    cmp     w0, #4
    b.eq    9b
    cmp     w0, #3
    b.ne    10f
91: add     x6, x6, #1                  // line ends after them
    cmp     x6, x3
    b.hs    10f
    ldrb    w0, [x6]
    bl      tok_class
    cmp     w0, #3
    b.eq    91b
10: mov     x0, x6
    br      x7

11: mov     x6, x2                      // rules 5-7: the text starts with blanks or line ends
    mov     x4, #0                      // position after the last line end seen
12: cmp     x6, x3
    b.hs    13f
    ldrb    w0, [x6]
    bl      tok_class
    sub     w1, w0, #2
    cmp     w1, #1
    b.hi    13f                         // neither blank nor line end: the run stops
    add     x6, x6, #1
    cmp     w0, #3
    csel    x4, x6, x4, eq
    b       12b
13: cbz     x4, 14f
    mov     x0, x4                      // rule 5
    br      x7
14: mov     x0, x6                      // rule 7 unless rule 6 shortens it
    cmp     x6, x3
    b.hs    15f
    sub     x1, x6, x2
    cmp     x1, #2
    b.lo    15f
    sub     x0, x6, #1                  // rule 6
15: br      x7

// tok_encode: x0 = text, x1 = length in bytes (ASCII), x2 = buffer for the
// token numbers (4 bytes each; needs room for one number per byte).
// Returns w0 = number of tokens.
tok_encode:
    stp     x29, x30, [sp, #-80]!
    stp     x19, x20, [sp, #16]
    stp     x21, x22, [sp, #32]
    stp     x23, x24, [sp, #48]
    stp     x25, x26, [sp, #64]
    mov     x19, x0
    add     x20, x0, x1
    mov     x21, x2
    mov     x22, x2
    ldr     x23, [x28, #V_MODEL]
    ldr     x24, [x23, #H_MERGE]
    add     x24, x23, x24
    ldr     w25, [x23, #H_MMASK]
    ldr     x26, [x23, #H_BYTETOK]
    add     x26, x23, x26
1:  cmp     x19, x20
    b.hs    9f
    mov     x0, x19
    mov     x1, x20
    bl      tok_piece
    mov     x9, x21                     // one token per character of the piece
2:  ldrb    w1, [x19], #1
    cmp     w1, #127
    mov     w2, #'?'                    // anything outside ASCII becomes a question mark
    csel    w1, w2, w1, hi
    ldr     w3, [x26, x1, lsl #2]
    cmn     w3, #1
    b.ne    3f
    ldr     w3, [x26, x2, lsl #2]
3:  str     w3, [x9], #4
    cmp     x19, x0
    b.lo    2b
    LDI     w16, 0x9e3779b1
    LDI     w17, 0x85ebca6b
4:  mov     w10, #-1                    // find the pair with the lowest rank
    mov     x11, #0
    mov     x12, x21
5:  add     x13, x12, #4
    cmp     x13, x9
    b.hs    7f
    ldp     w0, w1, [x12]
    mul     w5, w0, w16
    madd    w5, w1, w17, w5
    lsr     w5, w5, #7
6:  and     w5, w5, w25
    add     x6, x24, x5, lsl #4
    ldp     w7, w8, [x6]
    cmn     w7, #1
    b.eq    61f                         // empty slot: this pair has no merge
    cmp     w7, w0
    ccmp    w8, w1, #0, eq
    add     w5, w5, #1
    b.ne    6b
    ldp     w2, w3, [x6, #8]
    cmp     w2, w10
    b.hs    61f
    mov     w10, w2
    mov     x11, x12
    mov     w14, w3
61: add     x12, x12, #4
    b       5b
7:  cbz     x11, 8f                     // nothing left to merge in this piece
    ldp     w0, w1, [x11]
    mov     x12, x21
    mov     x13, x21
71: cmp     x12, x9
    b.hs    74f
    ldr     w2, [x12]
    add     x15, x12, #4
    cmp     x15, x9
    b.hs    72f
    ldr     w3, [x15]
    cmp     w2, w0
    ccmp    w3, w1, #0, eq
    b.ne    72f
    str     w14, [x13], #4              // the pair becomes one token
    add     x12, x12, #8
    b       71b
72: str     w2, [x13], #4
    add     x12, x12, #4
    b       71b
74: mov     x9, x13
    b       4b
8:  mov     x21, x9
    b       1b
9:  sub     x0, x21, x22
    lsr     x0, x0, #2
    ldp     x25, x26, [sp, #64]
    ldp     x23, x24, [sp, #48]
    ldp     x21, x22, [sp, #32]
    ldp     x19, x20, [sp, #16]
    ldp     x29, x30, [sp], #80
    ret

.endif                                  // DEMO_SELF

// tok_print: w0 = token number. Writes its characters to the screen and UART.
tok_print:
    stp     x29, x30, [sp, #-32]!
    stp     x19, x20, [sp, #16]
    mov     w0, w0
    ldr     x1, [x28, #V_MODEL]
    ldr     x2, [x1, #H_TOKENS]
    add     x2, x1, x2
    ldr     w3, [x1, #H_NVOCAB]
    add     x3, x3, #1
    add     x3, x2, x3, lsl #2          // the characters start behind the offset table
    ldr     w19, [x2, x0, lsl #2]
    add     w0, w0, #1
    ldr     w20, [x2, x0, lsl #2]
    add     x19, x3, x19
    add     x20, x3, x20
1:  cmp     x19, x20
    b.hs    2f
    ldrb    w0, [x19], #1
    bl      putc
    b       1b
2:  ldp     x19, x20, [sp, #16]
    ldp     x29, x30, [sp], #32
    ret
