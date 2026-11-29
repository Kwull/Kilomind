// smp.inc - start the other three cores and hand them work.
//
// Core 0 publishes a job (function pointer + job number) and signals with SEV.
// Each core calls the function with its core number in w0 and then writes the
// job number into its V_DONE slot. Idle cores sleep in WFE.

// smp_start: start cores 1..3. Their start results go to V_PSCI, their
// "running" flags to V_UP. Waits up to half a second for them.
smp_start:
    stp     x29, x30, [sp, #-32]!
    stp     x19, x20, [sp, #16]
    mov     w0, #1
    strb    w0, [x28, #V_UP]            // core 0 is running
    mov     x19, #1
1:
.ifdef QEMU
    adr     x1, secondary_entry         // Pi 4 (and QEMU's model of it): the cores wait on a spin
    mov     x2, #0xd8                   // table. They read it with their caches off, so the address
    ldr     x3, [x28, #V_NCOFF]         // has to go into RAM, not into our cache: write it through
    add     x2, x2, x3                  // the uncached view (found on the real board, 2026-11-28)
    str     x1, [x2, x19, lsl #3]
    dsb     sy
    sev
    mov     x0, #0
.else
    LDI     x0, 0xc4000003              // PSCI CPU_ON, handled by the firmware at EL3
    lsl     x1, x19, #MPIDR_SHIFT       // target core, as its MPIDR value
    adr     x2, secondary_entry
    mov     x3, #0
    smc     #0
.endif
    add     x1, x28, #V_PSCI
    str     w0, [x1, x19, lsl #2]
    add     x19, x19, #1
    cmp     x19, #4
    b.lo    1b
    mov     w20, #500                   // wait for the flags, 1 ms at a time
2:  ldr     w0, [x28, #V_UP]
    LDI     w1, 0x01010101
    cmp     w0, w1
    b.eq    3f
    mov     w0, #1
    bl      delay_ms
    subs    w20, w20, #1
    b.ne    2b
3:  ldr     w0, [x28, #V_UP]            // work is split over 4 cores, or done by core 0 alone
    LDI     w1, 0x01010101
    cmp     w0, w1
    mov     w0, #4
    mov     w1, #1
    csel    w0, w0, w1, eq
    str     w0, [x28, #V_NCORES]
    ldp     x19, x20, [sp, #16]
    ldp     x29, x30, [sp], #32
    ret

// secondary_entry: first code a started core runs (EL2, MMU off).
secondary_entry:
    msr     daifset, #0xf
    adr     x28, vars
    mrs     x0, mpidr_el1
    lsr     x0, x0, #MPIDR_SHIFT
    and     x19, x0, #3
    adr     x1, stack0_top
    add     x1, x1, x19, lsl #14        // one STACK_SIZE (16 KB) per core
    mov     sp, x1
    bl      cpu_init
    bl      mmu_on
    add     x1, x28, #V_UP
    mov     w0, #1
    strb    w0, [x1, x19]
    mov     x20, #0                     // last job done
1:  ldr     x0, [x28, #V_JOBSEQ]
    cmp     x0, x20
    b.eq    2f
    mov     x20, x0
    ldr     x1, [x28, #V_JOBFN]
    mov     w0, w19
    blr     x1
    add     x1, x28, #V_DONE
    str     x20, [x1, x19, lsl #3]
    b       1b
2:  wfe
    b       1b

// run_job: x0 = function. Runs it on every started core (core 0 included) and
// returns when all of them are done. The function gets its core number in w0
// and may clobber x0-x17 and v0-v31.
run_job:
    stp     x29, x30, [sp, #-32]!
    str     x19, [sp, #16]
    str     x0, [x28, #V_JOBFN]
    ldr     x19, [x28, #V_JOBSEQ]
    add     x19, x19, #1
    str     x19, [x28, #V_JOBSEQ]
    dsb     sy
    sev
    mov     x1, x0
    mov     w0, #0
    blr     x1
    mov     x2, #1
1:  add     x3, x28, #V_UP
    ldrb    w4, [x3, x2]
    cbz     w4, 3f                      // that core never started
    add     x3, x28, #V_DONE
2:  ldr     x4, [x3, x2, lsl #3]
    cmp     x4, x19
    b.ne    2b
3:  add     x2, x2, #1
    cmp     x2, #4
    b.lo    1b
    ldr     x19, [sp, #16]
    ldp     x29, x30, [sp], #32
    ret
