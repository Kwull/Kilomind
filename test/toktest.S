// toktest.S - emulator test for the tokenizer (QEMU virt).
// Request at REQ_BASE: number of strings, then per string its length and its
// bytes (padded to 4). Prints the token numbers of every string.

    .arch   armv8.2-a+crc+dotprod

.ifdef PRELOADED
.equ ALLRAM, 1
.endif
    .include "defs.inc"
    .include "boot.inc"
    .include "io.inc"
    .include "con.inc"
    .include "engine.inc"
    .include "tok.inc"

wrong_el:
    b       halt
run_job:                                // the engine code is only included for its constants
    ret

main:
    mov     w0, #0
    bl      uart_init
    LDI     x0, MODEL_BASE
    bl      eng_init
    cbnz    w0, halt
    LDI     x19, REQ_BASE
    ldr     w20, [x19], #4
1:  ldr     w21, [x19], #4              // length
    mov     x0, x19
    mov     x1, x21
    adr     x2, tokbuf
    bl      tok_encode
    mov     w22, w0
    adr     x23, tokbuf
    cbz     w22, 3f
2:  ldr     w1, [x23], #4
    adr     x0, s_id
    bl      kprintf
    subs    w22, w22, #1
    b.ne    2b
3:  mov     w0, #10
    bl      putc
    add     x21, x21, #3
    and     x21, x21, #~3
    add     x19, x19, x21
    subs    w20, w20, #1
    b.ne    1b
    adr     x0, s_done
    bl      puts
    b       halt

s_id:   .asciz "%d "
s_done: .asciz "tokenizer done\n"
    .balign 4

    .balign 4096, 0
_image_end:
.equ bss_start,  _image_end
.equ pgtable,    bss_start
.equ vars,       pgtable + 0x1000
.equ textbuf,    vars + 0x1000
.equ font,       textbuf
.equ tokbuf,     textbuf + 0x8000
.equ ropeskip,   tokbuf + 0x10000
.equ stacks,     ropeskip + 0x1000
.equ stack0_top, stacks + STACK_SIZE
.equ bss_end,    stacks + 4 * STACK_SIZE
