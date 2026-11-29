// io.inc - the firmware mailbox. (The UART routines and delay_ms are in
// boot.inc, where they fill the space in front of the exception vector.)

// ---------------------------------------------------------------- firmware mailbox

// mbox_send: x0 = request template (first word = length in bytes),
//            x1 = buffer, physical address, 16-byte aligned, in the first 1 GB.
// Copies the template into the buffer, sends it on the property channel and
// waits for the answer, which the firmware writes into the same buffer.
// Returns w0 = 0 on success, 1 = firmware reported an error, 2 = no answer.
// Clobbers x1-x7.
mbox_send:
    ldr     x7, [x28, #V_NCOFF]
    add     x7, x1, x7                  // where we can touch the buffer
    ldr     w2, [x0]
    mov     x3, #0
1:  ldr     w4, [x0, x3]
    str     w4, [x7, x3]
    add     x3, x3, #4
    cmp     x3, x2
    b.lo    1b
    dsb     sy
    LDI     x5, MBOX_BASE
    orr     w1, w1, #0xc0000000         // address as the firmware sees it
    orr     w1, w1, #8                  // channel 8: property tags
    mov     w3, #0x4000000              // upper bound for all the waiting below
2:  ldr     w4, [x5, #0x18]             // throw away stale answers
    tbnz    w4, #30, 3f
    ldr     w4, [x5]
    subs    w3, w3, #1
    b.ne    2b
3:  ldr     w4, [x5, #0x38]             // wait for room in the outgoing box
    tbz     w4, #31, 4f
    subs    w3, w3, #1
    b.ne    3b
    b       9f
4:  str     w1, [x5, #0x20]
5:  ldr     w4, [x5, #0x18]             // wait for an answer
    tbz     w4, #30, 6f
    subs    w3, w3, #1
    b.ne    5b
    b       9f
6:  ldr     w4, [x5]
    cmp     w4, w1
    b.ne    5b
    dsb     sy
    ldr     w0, [x7, #4]
    mov     w4, #0x80000000
    cmp     w0, w4
    cset    w0, ne
    ret
9:  mov     w0, #2
    ret

.macro PTAG id, vbytes, req             // header of one property tag
    .word   \id, \vbytes, \req
.endm
