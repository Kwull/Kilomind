// engtest.S - emulator test for the inference engine (QEMU virt, Cortex-A76).
//
// The model file and a request are put into RAM by QEMU's loader device:
//   model   at MODEL_BASE
//   request at REQ_BASE: number of prompt tokens, number of tokens to generate,
//           layer limit (0 = all), experts per token (0 = model default), then
//           the prompt token numbers.
// The program feeds the prompt, generates greedily and prints each token
// number. The test script then reads the scratch area out of the emulator and
// compares it with the Python reference.

    .arch   armv8.2-a+crc+dotprod

.ifdef PRELOADED
.equ ALLRAM, 1
.endif
    .include "defs.inc"
    .include "boot.inc"
    .include "io.inc"
    .include "con.inc"
    .include "smp.inc"
    .include "engine.inc"

.equ VIRT_RAM_GB, 3

wrong_el:
    mov     w0, #0
    bl      uart_init
    adr     x0, s_wrong_el
    bl      puts
    b       halt

main:
    mov     w0, #0
    bl      uart_init
    mov     w0, #VIRT_RAM_GB
    str     w0, [x28, #V_RAMGB]
    bl      pgt_build
    bl      mmu_on
    LDI     x0, NC_ALIAS
    str     x0, [x28, #V_NCOFF]
    bl      smp_start
    LDI     x0, MODEL_BASE
    bl      eng_init
    cbz     w0, 1f
    adr     x0, s_nomodel
    bl      puts
    b       halt
1:  ldr     x9, [x28, #V_MODEL]
    ldr     w1, [x9, #H_NLAYER]
    ldr     w2, [x9, #H_NEMBD]
    ldr     w3, [x9, #H_NVOCAB]
    ldr     x4, [x28, #V_WORK]
    ldr     x5, [x28, #V_KV]
    ldr     w6, [x28, #V_UP]
    adr     x0, s_model
    bl      kprintf
    add     x9, x28, #V_PSCI
    ldr     w1, [x9, #4]
    ldr     w2, [x9, #8]
    ldr     w3, [x9, #12]
    mrs     x4, mpidr_el1
    adr     x0, s_psci
    bl      kprintf
    LDI     x19, REQ_BASE
    ldr     w20, [x19]                  // prompt tokens
    ldr     w21, [x19, #4]              // tokens to generate
    ldr     w0, [x19, #8]
    str     w0, [x28, #V_DBGLAYERS]
    ldr     w0, [x19, #12]
    cbz     w0, 2f
    str     w0, [x28, #V_NUSED]
2:  add     x19, x19, #16
    mrs     x23, cntpct_el0
    cbz     w20, 4f
3:  ldr     w0, [x19], #4
    bl      eng_forward
    subs    w20, w20, #1
    b.ne    3b
4:  mrs     x0, cntpct_el0
    sub     x0, x0, x23
    ldr     x1, [x28, #V_FRQ]
    mov     x2, #1000
    mul     x0, x0, x2
    udiv    x1, x0, x1
    adr     x0, s_prompt
    bl      kprintf
    bl      eng_logits
    cbz     w21, 6f
5:  bl      eng_argmax
    mov     w22, w0
    mov     w1, w0
    adr     x0, s_tok
    bl      kprintf
    ldr     x9, [x28, #V_MODEL]
    ldr     w0, [x9, #H_IMEND]
    cmp     w22, w0
    b.eq    6f
    ldr     w0, [x9, #H_EOT]
    cmp     w22, w0
    b.eq    6f
    mov     w0, w22
    bl      eng_forward
    bl      eng_logits
    subs    w21, w21, #1
    b.ne    5b
6:  adr     x0, s_done
    bl      puts
    b       halt

s_wrong_el: .asciz "not at EL2\n"
s_nomodel:  .asciz "no model file found in RAM\n"
s_model:    .asciz "model: %d layers, width %d, %d tokens, work %X kv %X cores %x\n"
s_psci:     .asciz "core start results %x %x %x, mpidr %X\n"
s_prompt:   .asciz "prompt done in %d ms\n"
s_tok:      .asciz "tok %d\n"
s_done:     .asciz "engine done\n"
    .balign 4

    .balign 4096, 0
_image_end:
.equ bss_start,  _image_end
.equ pgtable,    bss_start
.equ vars,       pgtable + 0x1000
.equ textbuf,    vars + 0x1000
.equ font,       textbuf                // no screen in this test
.equ ropeskip,   textbuf + 0x8000
.equ stacks,     ropeskip + 0x1000
.equ stack0_top, stacks + STACK_SIZE
.equ bss_end,    stacks + 4 * STACK_SIZE
