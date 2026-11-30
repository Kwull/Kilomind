// kilomind.S - the chat terminal.
//
// Build targets: Raspberry Pi 5 (default) and the QEMU "virt" machine
// (--defsym VIRT=1). With --defsym PRELOADED=1 the model file is expected in
// RAM already (the emulator puts it there); otherwise it is read from the SD
// card.

    .arch   armv8.2-a+crc+dotprod

.equ EXPERT_MAP, 1                      // the live expert map (map.inc); the engine calls it if this is set

.ifdef PI4
.ifndef PI4EMU
.ifndef LEAN
.equ LEAN, 1                            // the owner's board only: no checks or reports that it does not need
.endif
.equ SD_LEAN, 1                         // card start for the owner's board only: 1.8 V, DDR50, no fallback (sd.inc)
.equ NOCRC, 1                           // no checksums on what is loaded
.endif
.endif

.ifdef SERKBD
.equ NOUSB, 1                           // keyboard on the serial line: no USB code
.endif
.ifdef DEMO_MIN
.equ DEMO_SELF, 1                       // the smallest build: the self-talk demo with everything
.equ ALLRAM, 1                          // read from the card before the chat starts, and no more
.endif
.ifdef PRELOADED
.equ ALLRAM, 1                          // every expert is in RAM from the start
.endif
.ifdef DEMO_SELF
.equ NOUSB, 1                           // the self-talk demo has no keyboard at all
.endif

    .include "defs.inc"
    .include "boot.inc"
    .include "io.inc"
    .include "con.inc"
    .include "smp.inc"
    .include "engine.inc"
    .include "tok.inc"
    .include "chat.inc"
    .include "map.inc"
.ifndef NOUSB
    .include "usbkbd.inc"
.endif
.ifndef PRELOADED
    .include "sd.inc"
    .include "load.inc"
.endif
.ifdef VIRT
    .include "plat_virt.inc"
.else
    .include "plat_pi5.inc"
.ifdef PI4
    .include "plat_pi4.inc"
.endif
.endif

.ifndef LEAN
wrong_el:
    mov     w0, #0
    bl      uart_init
    adr     x0, s_wrong_el
    bl      puts
    b       halt
.endif

main:
    mov     w0, #0x4d4b                 // the unpacker hands over where the file is in memory
    cmp     w23, w0                     // and how long (x21, x22, mark in x23). Started plain,
    b.eq    1f                          // the file is this program itself.
    adr     x21, _start
    adr     x22, _file_end
    sub     x22, x22, x21
1:
.ifdef DEMO_BYTES
    LDI     w22, DEMO_BYTES             // demo build: show the size of the release program
.endif
    str     w22, [x28, #V_SELFN]
    bl      plat_init
    bl      pgt_build
    bl      mmu_on
    LDI     x0, NC_ALIAS
    str     x0, [x28, #V_NCOFF]
    bl      con_init
    bl      logo
    bl      footer
    bl      smp_start
    bl      plat_late
.ifndef NOUSB
    bl      kbd_start
.endif
.ifndef PRELOADED
    bl      load_model
.ifdef DEMO_MIN
    cbnz    w0, halt
.else
    cbz     w0, 2f
    mov     w1, w0
.ifndef LEAN
    ldr     w2, [x28, #V_SDERR]
.endif
    adr     x0, s_loaderr
    bl      kprintf
    b       halt
2:
.endif
.endif
    LDI     x0, MODEL_BASE
    bl      eng_init
.ifndef LEAN                            // (lean: load_model has looked at the header already)
    cbz     w0, 1f
    adr     x0, s_nomodel
    bl      puts
    b       halt
.endif
1:
.ifndef LEAN
    ldr     x9, [x28, #V_MODEL]         // does everything fit into this board's RAM? The key/value
    ldr     w0, [x9, #H_NKV]            // cache is the last thing in memory.
    ldr     w1, [x9, #H_HDIM]
    add     w1, w1, #4
    mul     w0, w0, w1
    ldr     w1, [x9, #H_NCTX]
    mul     w0, w0, w1
    ldr     w1, [x9, #H_NLAYER]
    umull   x0, w0, w1                  // bytes of all keys
    ldr     x1, [x28, #V_KV]
    add     x0, x1, x0, lsl #1          // keys and values
.ifdef MODEL_TOP
    LDI     x1, MODEL_TOP
    cmp     x0, x1
    b.ls    3f
    LDI     x2, MODEL_BASE
    sub     x0, x0, x2
.else
    ldr     w1, [x28, #V_RAMGB]
    add     w1, w1, #RAM_BASE_GB
    lsl     x1, x1, #30
    cmp     x0, x1
    b.ls    3f
.endif
    lsr     x1, x0, #20
    adr     x0, s_noram
    bl      kprintf
    b       halt
.endif
3:
.ifdef PRELOADED
    bl      model_info
.endif
    bl      map_init
    mov     w0, #0
    bl      show_rate
    b       chat

.ifndef LEAN
s_wrong_el: .asciz "E01 not at EL2\n"
.endif
.ifndef LEAN
s_nomodel:  .asciz "E02 no model\n"
.endif
.ifdef DEMO_MIN
.else
.ifdef LEAN
s_loaderr:  .asciz "\nE03 %d\n"
.else
s_loaderr:  .asciz "\nE03 load failed: step %d, SD %x\n"
s_noram:    .asciz "E04 needs %d MB of RAM\n"
.endif
.endif
    .balign 4

font:
    .include "font.inc"

    .ascii  "MIND"                      // last bytes of the file: not zero, so the file ends here
_file_end:
    .balign 4096, 0
_image_end:
.equ bss_start,  _image_end
.equ pgtable,    bss_start
.equ mboxbuf,    pgtable + 0x1000       // firmware requests (Pi 5)
.equ mboxbuf2,   mboxbuf + 0x1000
.equ vars,       mboxbuf2 + 0x1000
.equ textbuf,    vars + 0x1000
.equ linebuf,    textbuf + 0x8000
.equ tokbuf,     linebuf + 0x1000
.equ adma_tbl,   tokbuf + 0x4000        // SD transfer descriptors
.equ ebits,      adma_tbl + 0x4000      // one bit per expert: in RAM or not
.equ usbmem,     ebits + 0x1000         // USB controller structures (only used uncached)
.equ mapbuf,     usbmem + 0x12000       // expert map: one byte per cell
.equ ropeskip,   mapbuf + 0x2000        // rotation for the positions dropped by trimming (chat.inc)
.equ stacks,     ropeskip + 0x1000
.equ stack0_top, stacks + STACK_SIZE
.equ bss_end,    stacks + 4 * STACK_SIZE
