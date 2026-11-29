// sdtest.S - emulator test for the SD card code, including DMA.
//
// QEMU's Raspberry Pi model has an SD controller without DMA, so this test
// runs on the "virt" machine with a standard SDHCI controller on PCI:
//   qemu-system-aarch64 -M virt,virtualization=on,highmem=off -cpu cortex-a72 ...
//       -device sdhci-pci -device sd-card,drive=sd0 -drive id=sd0,if=none,...
// The MMU stays off here, so all memory is uncached and V_NCOFF stays 0.

    .arch   armv8.2-a+crc

    .include "defs.inc"
    .include "boot.inc"
    .include "io.inc"
    .include "con.inc"
    .include "sd.inc"
    .include "sdprobe.inc"

wrong_el:
    mov     w0, #0
    bl      uart_init
    adr     x0, s_wrong_el
    bl      puts
    b       halt

main:
    mov     w0, #0
    bl      uart_init
    adr     x0, s_hello
    bl      puts
    LDI     x9, PCI_ECAM                // find the SD host controller on PCI bus 0
    mov     x10, #0
1:  add     x11, x9, x10, lsl #15
    ldr     w0, [x11, #8]               // class code in the top 24 bits
    lsr     w0, w0, #16
    mov     w1, #0x0805
    cmp     w0, w1
    b.eq    2f
    add     x10, x10, #1
    cmp     x10, #32
    b.lo    1b
    adr     x0, s_nodev
    bl      puts
    b       halt
2:  LDI     w0, SDHCI_BASE              // give it an address, switch on memory access and DMA
    str     w0, [x11, #0x10]
    mov     w0, #6
    strh    w0, [x11, #4]
    bl      st_sd
    adr     x0, s_done
    bl      puts
    b       halt

s_wrong_el: .asciz "not at EL2\n"
s_hello:    .asciz "\nsd test on the virt machine\n"
s_nodev:    .asciz "no SD host controller found on PCI\n"
s_done:     .asciz "probe done\n"
    .balign 4

    .balign 4096, 0
_image_end:
.equ bss_start,  _image_end
.equ pgtable,    bss_start
.equ vars,       pgtable + 0x1000
.equ textbuf,    vars + 0x1000
.equ font,       textbuf                // the screen is never used in this test
.equ adma_tbl,   textbuf + 0x8000
.equ stacks,     adma_tbl + 0x4000
.equ stack0_top, stacks + STACK_SIZE
.equ bss_end,    stacks + 4 * STACK_SIZE
