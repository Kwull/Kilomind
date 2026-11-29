// chat.inc - the conversation: read a line, feed it to the model, show the answer.

.equ LINE_MAX, 1000                     // longest input line in characters
.equ CTX_MARGIN, 48                     // tokens kept free at the end of the context

// getc: returns w0 = next character typed, or -1 if there is none. Characters
// come from the debug UART and from the USB keyboard.
getc:
.ifndef NOUART
    ldr     x1, [x28, #V_UART]
    cbz     x1, 1f
    ldr     w2, [x1, #0x18]
    tbnz    w2, #4, 1f                  // receive FIFO empty
    ldr     w0, [x1]
    and     w0, w0, #0xff
    ret
.endif
1:
.ifdef DEMO_KEYS
    b       demo_getkey                 // demo build: the program types its own questions
.endif
.ifdef SERKBD
    mov     w0, #-1
    ret
.else
    b       usb_getkey
.endif

.ifdef DEMO_KEYS
// demo_getkey: the demo build has no keyboard. It types a script by itself, at
// the speed of a person, and only while a line is being read (so that it does
// not stop an answer). Codes in the script:
//   1    wait here until every expert is in RAM (the map has no dark cells)
//   2    wait 16 seconds (time to look at the answer, or to take a photo)
//   3    wait 4 seconds
//   27   Esc: new chat        13   Enter
// At the end it starts again at demo_loop_at. Returns w0 = character or -1.
demo_getkey:
    ldr     w0, [x28, #V_RDL]
    cbz     w0, 9f
    mrs     x0, cntpct_el0
    ldr     x1, [x28, #V_DEMOT]
    cmp     x0, x1
    b.lo    9f
    ldr     x2, [x28, #V_FRQ]
    ldr     w3, [x28, #V_DEMOI]
    adr     x4, s_demo
    ldrb    w5, [x4, x3]
    cbnz    w5, 1f
    mov     w3, #(demo_loop_at - s_demo) // the end: again from the loop point
    b       8f
1:  cmp     w5, #1
    b.ne    2f
.ifndef PRELOADED
    ldr     w6, [x28, #V_ELOADED]
    ldr     w7, [x28, #V_ETOTAL]
    cmp     w6, w7
    b.lo    9f                          // not yet: stay on this code
.endif
    b       7f
2:  cmp     w5, #2
    b.ne    3f
    add     x1, x0, x2, lsl #4          // 16 s
    b       6f
3:  cmp     w5, #3
    b.ne    4f
    add     x1, x0, x2, lsl #2          // 4 s
6:  str     x1, [x28, #V_DEMOT]
    b       7f
4:  add     x1, x0, x2, lsr #4          // a character; the next one 60 to 110 ms later,
    and     x6, x0, #3                  // unevenly, as fingers type
    lsr     x7, x2, #6
    madd    x1, x6, x7, x1
    str     x1, [x28, #V_DEMOT]
    add     w3, w3, #1
    str     w3, [x28, #V_DEMOI]
    mov     w0, w5
    ret
7:  add     w3, w3, #1
8:  str     w3, [x28, #V_DEMOI]
9:  mov     w0, #-1
    ret

// The script. First one question right after the start, while the experts still
// come from the card (slow, orange cells). Then it waits for the full map and
// plays the loop: new chat, the same question again (fast), three more, new
// chat, a piece of code.
s_demo:
    .byte   3
    .ascii  "tell me a joke\r"
    .byte   1
demo_loop_at:
    .byte   2, 27, 3
    .ascii  "tell me a joke\r"
    .byte   2
    .ascii  "Write a haiku about a computer that is only 10 kilobytes.\r"
    .byte   2
    .ascii  "You run on a Toshiba T1200 from 1987 with no operating system. How does it feel?\r"
    .byte   2
    .ascii  "Explain in two sentences why the sky is blue.\r"
    .byte   2, 27, 3
    .ascii  "Write a Python function that checks if a number is prime.\r"
    .byte   2, 2
    .byte   0
    .balign 4
.endif

// read_line: lets the user type a line (Backspace works, Enter ends it).
// The text goes to linebuf. Returns w0 = its length.
//
// While nothing is being typed, the pieces of the line that are complete run
// through the model already (prefill), so less is left to do after Enter and
// the experts the question needs are fetched from the card early. V_FED says
// how many characters are done. The last piece of the line is never fed: more
// typing can change its tokens, but not those of the pieces before it.
// After a Backspace only the pieces that are still complete stay in the model.
read_line:
    stp     x29, x30, [sp, #-32]!
    stp     x19, x20, [sp, #16]
    adr     x19, linebuf
    str     wzr, [x28, #V_LLEN]
    str     wzr, [x28, #V_FED]
    str     wzr, [x28, #V_KPEND]
    ldr     w0, [x28, #V_POS]
    str     w0, [x28, #V_LPOS]
.ifdef DEMO_KEYS
    mov     w0, #1
    str     w0, [x28, #V_RDL]
    mrs     x0, cntpct_el0              // the demo starts typing 2 seconds from now
    ldr     x1, [x28, #V_FRQ]
    add     x0, x0, x1, lsl #1
    str     x0, [x28, #V_DEMOT]
.endif
1:  ldr     w0, [x28, #V_KPEND]         // a key that came in while the model was busy goes first
    str     wzr, [x28, #V_KPEND]
    cbnz    w0, 5f
    bl      getc
    cmn     w0, #1
    b.ne    5f
    mrs     x0, cntpct_el0              // nothing typed: blink the cursor, about 3 times a second
    ubfx    w0, w0, #24, #1
    ldr     w1, [x28, #V_CURS]
    cmp     w0, w1
    b.eq    11f
    str     w0, [x28, #V_CURS]
    mov     w1, #127
    cmp     w0, #0
    mov     w0, #32
    csel    w0, w1, w0, ne
    bl      cursor
11: mrs     x0, cntpct_el0              // move the colour wave in the header, about 25 times a second
    ubfx    w0, w0, #21, #1
    ldr     w1, [x28, #V_ANIM]
    cmp     w0, w1
    b.eq    12f
    str     w0, [x28, #V_ANIM]
    ldr     w0, [x28, #V_PHASE]
    add     w0, w0, #6
    str     w0, [x28, #V_PHASE]
    bl      logo
12: bl      map_tick                    // the expert map fades
    bl      prefill                     // and use the time
    cbnz    w0, 1b
    mov     w0, #-1                     // nothing to compute: no layer marker on the map
    bl      map_mark
.ifndef PRELOADED
    bl      load_idle                   // nothing to feed either: fetch an expert
.endif
    b       1b
5:  mov     w20, w0
    mov     w0, #32                     // take the cursor away; it comes back at its new place
    bl      cursor
    mov     w0, #-1
    str     w0, [x28, #V_CURS]
    mov     w0, w20
    ldr     w20, [x28, #V_LLEN]
    cmp     w0, #13
    b.eq    4f
    cmp     w0, #10
    b.eq    4f
    cmp     w0, #8
    b.eq    2f
    cmp     w0, #127
    b.eq    2f
    cmp     w0, #27                     // Esc: a new chat on an empty screen
    b.eq    new_chat
    sub     w1, w0, #32                 // printable characters only
    cmp     w1, #95
    b.hs    1b
    cmp     w20, #LINE_MAX
    b.hs    1b
    strb    w0, [x19, x20]
    add     w20, w20, #1
    str     w20, [x28, #V_LLEN]
    bl      putc
    b       1b
2:  cbz     w20, 1b
    sub     w20, w20, #1
    str     w20, [x28, #V_LLEN]
    bl      unfeed
    mov     w0, #8
    bl      putc
    b       1b
4:  mov     w0, #10
    bl      putc
.ifdef DEMO_KEYS
    str     wzr, [x28, #V_RDL]
.endif
    mov     w0, w20
    ldp     x19, x20, [sp, #16]
    ldp     x29, x30, [sp], #32
    ret

// unfeed: a character was erased. Keeps in the model only the pieces that are
// still pieces of the line and not its last one, and sets the context position
// back to the end of them. A piece in front of the last one does not depend on
// the text behind it, so what the model has computed for it stays valid.
unfeed:
    stp     x29, x30, [sp, #-48]!
    stp     x19, x20, [sp, #16]
    stp     x21, x22, [sp, #32]
    ldr     w21, [x28, #V_FED]
    cbz     w21, 9f
    adr     x19, linebuf
    ldr     w20, [x28, #V_LLEN]
    mov     w22, #0                     // end of the pieces that stay
1:  cmp     w22, w20
    b.hs    2f
    add     x0, x19, x22
    add     x1, x19, x20
    bl      tok_piece
    sub     x0, x0, x19
    cmp     w0, w20
    b.hs    2f                          // the last piece of the line
    cmp     w0, w21
    b.hi    2f                          // was not fed
    mov     w22, w0
    b       1b
2:  str     w22, [x28, #V_FED]
    mov     x0, x19
    mov     w1, w22
    adr     x2, tokbuf
    bl      tok_encode                  // how many tokens these pieces are
    ldr     w1, [x28, #V_LPOS]
    add     w0, w0, w1
    str     w0, [x28, #V_POS]
9:  ldp     x21, x22, [sp, #32]
    ldp     x19, x20, [sp, #16]
    ldp     x29, x30, [sp], #48
    ret

// prefill: runs the next complete piece of the typed line through the model,
// if there is one and the context has room. Returns w0 = 1 if it did.
prefill:
    stp     x29, x30, [sp, #-48]!
    stp     x19, x20, [sp, #16]
    stp     x21, x22, [sp, #32]
    adr     x19, linebuf
    ldr     w20, [x28, #V_LLEN]
    ldr     w21, [x28, #V_FED]
    cmp     w21, w20
    b.hs    8f
    add     x0, x19, x21
    add     x1, x19, x20
    bl      tok_piece
    sub     x22, x0, x19                // where the piece ends
    cmp     w22, w20
    b.hs    8f                          // at the end of the line: it may still grow
    add     x0, x19, x21
    sub     x1, x22, x21
    adr     x2, tokbuf
    bl      tok_encode
    mov     w21, w0                     // its tokens
    ldr     x9, [x28, #V_MODEL]
    ldr     w1, [x9, #H_NCTX]
    ldr     w2, [x28, #V_POS]
    add     w2, w2, w21
    add     w2, w2, #CTX_MARGIN
    cmp     w2, w1
    b.hs    8f                          // no room: the check after Enter deals with it
    str     w22, [x28, #V_FED]
    adr     x0, type_poll
    str     x0, [x28, #V_HOOK]
    adr     x22, tokbuf
1:  ldr     w0, [x22], #4
    bl      eng_forward
    subs    w21, w21, #1
    b.ne    1b
    str     xzr, [x28, #V_HOOK]
.ifdef TRACE_PREFILL
    mov     w0, #'~'                    // tests: one mark on the UART per piece fed
    bl      uart_putc
.endif
    mov     w0, #1
    b       9f
8:  mov     w0, #0
9:  ldp     x21, x22, [sp, #32]
    ldp     x19, x20, [sp, #16]
    ldp     x29, x30, [sp], #48
    ret

// type_poll: the engine calls this between layers during prefill. Takes typed
// characters into the line and shows them, so typing stays smooth while the
// model works. Enter, Backspace and other keys wait in V_KPEND for read_line.
type_poll:
    stp     x29, x30, [sp, #-16]!
1:  ldr     w0, [x28, #V_KPEND]
    cbnz    w0, 9f
    bl      getc
    cmn     w0, #1
    b.eq    9f
    sub     w1, w0, #32
    cmp     w1, #95
    b.hs    2f
    ldr     w2, [x28, #V_LLEN]
    cmp     w2, #LINE_MAX
    b.hs    1b
    adr     x3, linebuf
    strb    w0, [x3, x2]
    add     w2, w2, #1
    str     w2, [x28, #V_LLEN]
    bl      putc
    b       1b
2:  str     w0, [x28, #V_KPEND]
9:  ldp     x29, x30, [sp], #16
    ret

// feed_list: w0 = which fixed part of the prompt (0 = start of a chat,
// 1 = "now the assistant answers", 2 = "now the user speaks again").
// Runs its tokens through the model.
feed_list:
    stp     x29, x30, [sp, #-32]!
    stp     x19, x20, [sp, #16]
    ldr     x1, [x28, #V_MODEL]
    ldr     x19, [x1, #H_PROMPT]
    add     x19, x1, x19
1:  ldr     w20, [x19], #4              // length of this list
    cbz     w0, 2f
    add     x19, x19, x20, lsl #2       // skip it
    sub     w0, w0, #1
    b       1b
2:  cbz     w20, 3f
    ldr     w0, [x19], #4
    bl      eng_forward
    sub     w20, w20, #1
    b       2b
3:  ldp     x19, x20, [sp, #16]
    ldp     x29, x30, [sp], #32
    ret

// new_chat: wipe the text area, then start again from the system prompt.
new_chat:
    adr     x0, textbuf
    mov     w1, #0x8000
1:  str     xzr, [x0], #8
    subs    w1, w1, #8
    b.ne    1b
    bl      con_redraw
    str     wzr, [x28, #V_CX]
    ldr     w0, [x28, #V_TOP]
    str     w0, [x28, #V_CY]
    b       chat

// trim: the context is full. Forgets the older half of the conversation; the
// system prompt stays. In every layer's keys and values the newer half moves
// down to where the conversation began. The tokens keep the positions they were
// computed with and new ones go on counting from there: the model only sees
// position differences. The position table ends at the context size, so the
// count beyond it is kept as an extra rotation (ropeskip) that every new key and
// query gets on top of the table's; here it is turned on by the number dropped.
// Returns w3 = tokens dropped. Clobbers x0-x15, v0-v5.
trim:
    stp     x29, x30, [sp, #-16]!
    ldr     x9, [x28, #V_MODEL]
    ldr     x11, [x9, #H_PROMPT]
    ldr     w11, [x9, x11]              // tokens of the system prompt
    ldr     w2, [x28, #V_POS]
    sub     w3, w2, w11
    lsr     w3, w3, #1                  // tokens to drop
    sub     w2, w2, w3
    str     w2, [x28, #V_POS]
    ldr     w12, [x9, #H_NKV]
    ldr     w13, [x9, #H_HDIM]
    add     w13, w13, #4
    mul     w12, w12, w13               // bytes per position (see kv_slot)
    ldr     w13, [x9, #H_NCTX]
    umull   x13, w13, w12               // bytes of a layer's keys (or values) for the whole context
    umull   x11, w11, w12               // bytes of them for the prompt
    umull   x6, w3, w12                 // bytes dropped
    ldr     x14, [x28, #V_KV]
    ldr     w15, [x9, #H_NLAYER]
    lsl     w15, w15, #1                // keys and values of every layer
6:  add     x0, x14, x11
    add     x10, x0, x6
    mov     x1, x13                     // (moves up to the end of the array: simple, and the rest is unused)
    sub     x1, x1, x11
    sub     x1, x1, x6
7:  ldr     q0, [x10], #16
    str     q0, [x0], #16
    subs    x1, x1, #16
    b.hi    7b
    add     x14, x14, x13
    subs    w15, w15, #1
    b.ne    6b
    adr     x0, ropeskip
    ldr     x1, [x9, #H_ROPE]
    add     x1, x9, x1
    ldr     w2, [x9, #H_HDIM]
    umull   x4, w3, w2
    add     x1, x1, x4, lsl #2          // the table's row for "dropped" positions
    mov     w15, w3
    bl      rope
    mov     w3, w15
    ldp     x29, x30, [sp], #16
    ret

// chat: never returns.
chat:
    adr     x0, stack0_top              // (also entered from inside read_line)
    mov     sp, x0
    str     wzr, [x28, #V_POS]          // empty context, then the system prompt
    ldr     x9, [x28, #V_MODEL]
    ldr     x10, [x9, #H_START]
.ifndef LEAN                            // (lean: the model file on the card has the start state)
    cbz     x10, 8f
.endif
    add     x10, x9, x10                // the model file has the cache after the system prompt:
    ldr     x11, [x9, #H_PROMPT]        // copy it in place of running the prompt
    ldr     w11, [x9, x11]              // tokens of the system prompt
    str     w11, [x28, #V_POS]
    ldr     w12, [x9, #H_NKV]
    ldr     w13, [x9, #H_HDIM]
    add     w13, w13, #4
    mul     w12, w12, w13               // bytes per position (see kv_slot)
    ldr     w13, [x9, #H_NCTX]
    umull   x13, w13, w12               // bytes of a layer's keys (or values) for the whole context
    umull   x11, w11, w12               // bytes of them for the prompt
    ldr     x14, [x28, #V_KV]
    ldr     w15, [x9, #H_NLAYER]
    lsl     w15, w15, #1                // keys and values of every layer
6:  mov     x0, x14
    mov     x1, x11
7:  ldr     q0, [x10], #16
    str     q0, [x0], #16
    subs    x1, x1, #16
    b.ne    7b
    add     x14, x14, x13
    subs    w15, w15, #1
    b.ne    6b
.ifndef LEAN
    b       1f
8:  mov     w0, #0
    bl      feed_list
.endif
1:  mov     w0, #0x80                   // the user's text in the highlight colour
    str     w0, [x28, #V_ATTR]
    adr     x0, s_prompt
    bl      puts
    bl      read_line
    str     wzr, [x28, #V_ATTR]
    cbz     w0, 1b
    mov     w19, w0
    mov     w0, #127                    // a block where the answer will start, while the model works
    bl      cursor
    mov     w0, w19
    ldr     w3, [x28, #V_FED]           // the start of the line may be in the model already
    sub     w1, w0, w3
    adr     x0, linebuf
    add     x0, x0, x3
    adr     x2, tokbuf
    bl      tok_encode
    mov     w19, w0
21: ldr     x9, [x28, #V_MODEL]         // room left in the context?
    ldr     w1, [x9, #H_NCTX]
    ldr     w2, [x28, #V_POS]
    add     w2, w2, w19
    add     w2, w2, #CTX_MARGIN
    cmp     w2, w1
    b.lo    2f
    bl      trim                        // no: forget the older half of the conversation
    cbnz    w3, 21b
    b       chat                        // nothing left to forget: the question alone is too long
2:  adr     x20, tokbuf
3:  ldr     w0, [x20], #4
    bl      eng_forward
    subs    w19, w19, #1
    b.ne    3b
    mov     w0, #1
    bl      feed_list
    mov     w21, #0                     // tokens in this answer
    str     wzr, [x28, #V_RATE]
    mrs     x22, cntpct_el0
4:  bl      eng_logits
    bl      eng_argmax
    mov     w23, w0
    ldr     x9, [x28, #V_MODEL]
    ldr     w0, [x9, #H_IMEND]
    cmp     w23, w0
    b.eq    5f
    ldr     w0, [x9, #H_EOT]
    cmp     w23, w0
    b.eq    5f
    mov     w0, w23
    bl      tok_print
    mov     w0, #127
    bl      cursor
    add     w21, w21, #1
.ifdef DEMO_KEYS
    cmp     w21, #2                     // demo: no rate from one token alone, it reads far too high
    b.lo    42f
.endif
    bl      6f                          // live tokens per second in the header
42:
    mov     w0, w23
    bl      eng_forward
    ldr     x9, [x28, #V_MODEL]
    ldr     w1, [x9, #H_NCTX]
    ldr     w2, [x28, #V_POS]
    add     w2, w2, #CTX_MARGIN
    cmp     w2, w1
    b.lo    41f
    cmp     w21, w1, lsr #1             // context full in the middle of an answer: an answer longer
    b.hs    5f                          // than half the context ends here (a model that repeats
    bl      trim                        // itself would never stop); else make room and go on
41: bl      getc                        // any key stops the answer
    cmn     w0, #1
    b.eq    4b
5:  mov     w0, #32
    bl      cursor
    cbz     w21, 7f
    bl      6f                          // the final rate
7:  mov     w1, w21
    ldr     w2, [x28, #V_RATE]          // speed of this answer
    mov     w3, #100
    mul     w2, w2, w3
    ldr     w3, [x28, #V_POS]           // how full the context is
    ldr     x9, [x28, #V_MODEL]
    ldr     w4, [x9, #H_NCTX]
    adr     x0, s_stats
    bl      kprintf
    b       8f
6:  mrs     x0, cntpct_el0              // tokens so far / time so far, in tenths per second
    sub     x0, x0, x22
    ldr     x1, [x28, #V_FRQ]
    mov     w2, #10
    mul     x1, x1, x2
    mov     w3, w21
    mul     x1, x1, x3
    udiv    x0, x1, x0
    str     w0, [x28, #V_RATE]
    b       show_rate
8:
.ifndef PRELOADED
.ifndef LEAN                            // (lean: the map shows which experts are in RAM)
    ldr     w1, [x28, #V_ELOADED]       // while experts are still on the card, say how many are in
    ldr     w2, [x28, #V_ETOTAL]
    cmp     w1, w2
    b.hs    6f
    adr     x0, s_inram
    bl      kprintf
6:
.endif
.endif
    mov     w0, #10
    bl      putc
    mov     w0, #2
    bl      feed_list
    b       1b

s_prompt:   .asciz "> "
s_stats:    .asciz "\n[%d tokens, %t t/s, context %d of %d]\n"
.ifndef LEAN
s_inram:    .asciz "[%d of %d experts loaded]\n"
.endif
    .balign 4
