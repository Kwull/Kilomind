// engine.inc - the model: one token in, scores for the next token out.
//
// Qwen3 family, dense or mixture of experts (a dense model is a model with
// one expert). The model file is described in docs/model-format.md and made
// by tools/convert.py. tools/ref.py is the same computation in Python and is
// what this code is tested against.
//
// Register use inside the engine (core 0): x26 = model file, x27 = scratch
// area, x25 = record of the current layer, w24 = number of the current layer.

// ---- model file header
.equ H_SIZE,     8
.equ H_NLAYER,   24
.equ H_NEMBD,    28
.equ H_NHEAD,    32
.equ H_NKV,      36
.equ H_HDIM,     40
.equ H_NFF,      44
.equ H_NEXP,     48
.equ H_NUSED,    52
.equ H_NVOCAB,   56
.equ H_NCTX,     60
.equ H_EPS,      64
.equ H_ASCALE,   68
.equ H_START,    72                     // key/value cache after the system prompt (0 = not stored)
.equ H_EMBD,     256                    // matrix descriptor of the embedding table
.equ H_ROPE,     80
.equ H_LAYERS,   88
.equ H_OUTNORM,  96
.equ H_HEAD,     104                    // matrix descriptor of the output layer
.equ H_TOKENS,   128
.equ H_MERGE,    136
.equ H_MMASK,    144
.equ H_BYTETOK,  152
.equ H_PROMPT,   160
.equ H_EOS,      168
.equ H_IMEND,    172
.equ H_EOT,      176
.equ H_NAME,     192                    // model name, text, up to 63 characters
.equ H_SHARED,   280                    // bytes that must be in RAM before the first token
.equ H_ECRC,     288                    // table: CRC-32 of every expert
.equ MODEL_MAGIC, 0x334C3550            // "P5L3"; the converter changes it when the format changes

// ---- layer record
.equ L_ANORM,    0
.equ L_QNORM,    8
.equ L_KNORM,    16
.equ L_FNORM,    24
.equ L_ROUTER,   32
.equ L_STRIDE,   40
.equ L_Q,        48
.equ L_K,        72
.equ L_V,        96
.equ L_O,        120
.equ L_GATE,     144
.equ L_UP,       168
.equ L_DOWN,     192
.equ L_ESIZE,    216                    // bytes of one expert of this layer
.equ LAYER_REC,  256

// ---- matrix descriptor
.equ D_OFF,      0
.equ D_ROWS,     8
.equ D_COLS,     12
.equ D_TYPE,     16
.equ D_RB,       20                     // bytes per row

// ---- scratch area (fixed slots, sized for the largest model we plan for)
.equ W_HID,      0x00000                // hidden state, n_embd floats
.equ W_XN,       0x04000                // normalised hidden state
.equ W_Q,        0x08000                // queries of all heads
.equ W_ATT,      0x0c000                // attention result of all heads
.equ W_TMP,      0x10000
.equ W_FY,       0x14000                // sum over the experts
.equ W_FG,       0x18000                // gate, n_ff floats
.equ W_FU,       0x28000                // up
.equ W_XA,       0x38000                // kernel input A (see quant)
.equ W_XB,       0x40000                // kernel input B
.equ W_RLOG,     0x48000                // router scores
.equ W_SEL,      0x49000                // chosen experts: 16 numbers, then 16 weights
.equ W_LOGITS,   0x50000                // score of every token (up to 176,000)
.equ W_SCORE,    0x100000               // attention scores: 256 KB per core
.equ W_END,      0x200000
.equ X_BSUM,     0x4000                 // inside a kernel input: block sums
.equ X_DXS,      0x5000                 // inside a kernel input: scale of each block

// ---------------------------------------------------------------- set-up

// eng_init: x0 = model file in RAM. Returns w0 = 0 if it looks right.
eng_init:
    ldr     w1, [x0]
    LDI     w2, MODEL_MAGIC
    cmp     w1, w2
    b.ne    1f
    str     x0, [x28, #V_MODEL]
.ifdef WORK_BASE
    LDI     x1, WORK_BASE               // scratch area at a fixed place
.else
    ldr     x1, [x0, #H_SIZE]
    add     x1, x0, x1
    add     x1, x1, #0x1ff, lsl #12     // scratch area: next 2 MB boundary behind the model
    add     x1, x1, #0xfff
    and     x1, x1, #0xffffffffffe00000
.endif
    str     x1, [x28, #V_WORK]
    add     x1, x1, #W_END
    str     x1, [x28, #V_KV]
    ldr     w1, [x0, #H_NUSED]
.ifdef FORCE_EXPERTS
    mov     w1, #FORCE_EXPERTS          // build option: experts used per token
.endif
    str     w1, [x28, #V_NUSED]
    str     wzr, [x28, #V_POS]
.ifndef DEMO_SELF
    ldr     x1, [x0, #H_ROPE]           // The extra rotation for positions dropped by trimming
    add     x1, x0, x1                  // (chat.inc) starts as the table's row for position 0,
    adr     x2, ropeskip                // which turns nothing. It is never set back: a new chat
    ldr     w3, [x0, #H_HDIM]           // after trimming just has a gap in its positions.
2:  ldr     w4, [x1], #4
    str     w4, [x2], #4
    subs    w3, w3, #1
    b.ne    2b
.endif
    mov     w0, #0
    ret
1:  mov     w0, #1
    ret

// ---------------------------------------------------------------- small vector routines

// fdot: x0, x1 = float vectors, w2 = length (multiple of 16). Returns s0.
// Clobbers x0-x2, v0-v5.
fdot:
    movi    v0.4s, #0
    movi    v1.4s, #0
1:  ldp     q2, q3, [x0], #32
    ldp     q4, q5, [x1], #32
    fmla    v0.4s, v2.4s, v4.4s
    fmla    v1.4s, v3.4s, v5.4s
    ldp     q2, q3, [x0], #32
    ldp     q4, q5, [x1], #32
    fmla    v0.4s, v2.4s, v4.4s
    fmla    v1.4s, v3.4s, v5.4s
    subs    w2, w2, #16
    b.ne    1b
    fadd    v0.4s, v0.4s, v1.4s
    faddp   v0.4s, v0.4s, v0.4s
    faddp   s0, v0.2s
    ret

// faxpy: x0 = destination, x1 = source, s0 = factor, w2 = length (multiple of 8).
// destination += factor * source. Clobbers x0-x2, v0-v4.
faxpy:
    dup     v0.4s, v0.s[0]
1:  ldp     q1, q2, [x1], #32
    ldp     q3, q4, [x0]
    fmla    v3.4s, v1.4s, v0.4s
    fmla    v4.4s, v2.4s, v0.4s
    stp     q3, q4, [x0], #32
    subs    w2, w2, #8
    b.ne    1b
    ret

// vzero: x0 = destination, w1 = length in floats (multiple of 8). Clobbers x0, w1, v0.
vzero:
    movi    v0.4s, #0
1:  stp     q0, q0, [x0], #32
    subs    w1, w1, #8
    b.ne    1b
    ret

// rmsnorm: x0 = input, x1 = weights, x2 = output (may be the input), w3 = length
// (multiple of 4). output = input / sqrt(mean(input^2) + eps) * weights.
// Clobbers x0-x5, v0-v2.
rmsnorm:
    movi    v0.4s, #0
    mov     x4, x0
    mov     w5, w3
1:  ldr     q1, [x4], #16
    fmla    v0.4s, v1.4s, v1.4s
    subs    w5, w5, #4
    b.ne    1b
    faddp   v0.4s, v0.4s, v0.4s
    faddp   s0, v0.2s
    ucvtf   s1, w3
    fdiv    s0, s0, s1
    ldr     x4, [x28, #V_MODEL]
    ldr     s1, [x4, #H_EPS]
    fadd    s0, s0, s1
    fsqrt   s0, s0
    fmov    s1, #1.0
    fdiv    s0, s1, s0
    dup     v0.4s, v0.s[0]
2:  ldr     q1, [x0], #16
    ldr     q2, [x1], #16
    fmul    v1.4s, v1.4s, v0.4s
    fmul    v1.4s, v1.4s, v2.4s
    str     q1, [x2], #16
    subs    w3, w3, #4
    b.ne    2b
    ret

// expf: s0 = x. Returns s0 = e^x (x is limited to -87..88). Clobbers s1-s3, x9, w10.
expf:
    adr     x9, exp_c
    ldp     s1, s2, [x9]
    fmin    s0, s0, s1
    fmax    s0, s0, s2
    ldp     s1, s2, [x9, #8]
    fmul    s3, s0, s1                  // n = round(x / ln 2)
    frintn  s3, s3
    fcvtzs  w10, s3
    fmsub   s0, s3, s2, s0              // r = x - n * ln 2, in two steps for accuracy
    ldr     s2, [x9, #16]
    fmsub   s0, s3, s2, s0
    ldp     s1, s2, [x9, #20]           // e^r = 1 + r + r^2 * P(r)
    fmadd   s1, s1, s0, s2
    ldp     s2, s3, [x9, #28]
    fmadd   s1, s1, s0, s2
    fmadd   s1, s1, s0, s3
    ldp     s2, s3, [x9, #36]
    fmadd   s1, s1, s0, s2
    fmadd   s1, s1, s0, s3
    fmul    s2, s0, s0
    fmadd   s1, s1, s2, s0
    fmov    s2, #1.0
    fadd    s1, s1, s2
    add     w10, w10, #127              // times 2^n
    lsl     w10, w10, #23
    fmov    s2, w10
    fmul    s0, s1, s2
    ret
exp_c:
    .float  88.0, -87.0, 1.44269504088896341, 0.693359375, -2.12194440e-4
    .float  1.9875691500e-4, 1.3981999507e-3, 8.3334519073e-3, 4.1665795894e-2, 1.6666665459e-1, 5.0000001201e-1

// rope: x0 = one head's vector, x1 = table row of this position (cos, then sin),
// w2 = head size. Rotates the pairs (i, i + half). Clobbers x0-x4, v0-v5.
rope:
    lsr     w2, w2, #1
    add     x3, x0, x2, lsl #2
    add     x4, x1, x2, lsl #2
1:  ldr     q0, [x0]
    ldr     q1, [x3]
    ldr     q2, [x1], #16
    ldr     q3, [x4], #16
    fmul    v4.4s, v0.4s, v2.4s
    fmls    v4.4s, v1.4s, v3.4s
    fmul    v5.4s, v0.4s, v3.4s
    fmla    v5.4s, v1.4s, v2.4s
    str     q4, [x0], #16
    str     q5, [x3], #16
    subs    w2, w2, #4
    b.ne    1b
    ret

// ---------------------------------------------------------------- quantised matrices

// quant: x0 = float input, w1 = length (multiple of 256), x2 = kernel input to fill.
// Per block of 256: the values scaled to -127..127 and rounded, stored in the
// interleaved order the kernels read; the sum of every 16 values; the scale.
// Clobbers x0-x6, v0-v7, v16-v23.
.macro CONV16 dst
    ldp     q2, q3, [x0], #32
    ldp     q4, q5, [x0], #32
    fmul    v2.4s, v2.4s, v1.4s
    fmul    v3.4s, v3.4s, v1.4s
    fmul    v4.4s, v4.4s, v1.4s
    fmul    v5.4s, v5.4s, v1.4s
    fcvtns  v2.4s, v2.4s
    fcvtns  v3.4s, v3.4s
    fcvtns  v4.4s, v4.4s
    fcvtns  v5.4s, v5.4s
    sqxtn   v2.4h, v2.4s
    sqxtn2  v2.8h, v3.4s
    sqxtn   v4.4h, v4.4s
    sqxtn2  v4.8h, v5.4s
    sqxtn   \dst\().8b, v2.8h
    sqxtn2  \dst\().16b, v4.8h
    saddlv  h6, \dst\().16b
    str     h6, [x3], #2
.endm

quant:
    add     x3, x2, #X_BSUM
    add     x4, x2, #X_DXS
    lsr     w1, w1, #8
    LDI     w5, 0x42fe0000              // 127.0
    fmov    s7, w5
1:  mov     x5, x0                      // largest magnitude in the block
    mov     w6, #16
    movi    v0.4s, #0
2:  ldp     q1, q2, [x5], #32
    ldp     q3, q4, [x5], #32
    fabs    v1.4s, v1.4s
    fabs    v2.4s, v2.4s
    fabs    v3.4s, v3.4s
    fabs    v4.4s, v4.4s
    fmax    v1.4s, v1.4s, v2.4s
    fmax    v3.4s, v3.4s, v4.4s
    fmax    v0.4s, v0.4s, v1.4s
    fmax    v0.4s, v0.4s, v3.4s
    subs    w6, w6, #1
    b.ne    2b
    fmaxv   s0, v0.4s
    fmov    s1, wzr
    fmov    s2, wzr
    fcmp    s0, #0.0
    b.eq    3f
    fdiv    s1, s7, s0                  // values times this give -127..127
    fdiv    s2, s0, s7                  // and this is the size of one step
3:  str     s2, [x4], #4
    dup     v1.4s, v1.s[0]
    mov     w6, #4
4:  CONV16  v16
    CONV16  v17
    CONV16  v18
    CONV16  v19
    trn1    v20.4s, v16.4s, v17.4s      // 4x4 transpose of the four-byte pieces
    trn2    v21.4s, v16.4s, v17.4s
    trn1    v22.4s, v18.4s, v19.4s
    trn2    v23.4s, v18.4s, v19.4s
    trn1    v16.2d, v20.2d, v22.2d
    trn1    v17.2d, v21.2d, v23.2d
    trn2    v18.2d, v20.2d, v22.2d
    trn2    v19.2d, v21.2d, v23.2d
    stp     q16, q17, [x2], #32
    stp     q18, q19, [x2], #32
    subs    w6, w6, #1
    b.ne    4b
    subs    w1, w1, #1
    b.ne    1b
    ret

// The kernels: one row of a quantised matrix times the prepared input.
//   x0 = row, x1 = input bytes, x2 = block sums, x3 = block scales, w4 = blocks
//   returns s0. Clobbers x0-x5, v0-v7, v16-v28. Needs v31 = 3, v30 = 15,
//   v29 = 4 in every byte.
// Per block: sum over 16 sub-blocks of scale * (codes . input), minus
// mins . block sums, each times its float factor.

.macro SCALES src                       // 16 signed bytes -> v2..v5 as 4 x 32 bits each
    sxtl    v21.8h, \src\().8b
    sxtl2   v22.8h, \src\().16b
    sxtl    v2.4s, v21.4h
    sxtl2   v3.4s, v21.8h
    sxtl    v4.4s, v22.4h
    sxtl2   v5.4s, v22.8h
.endm

// DOTS: 64 codes in v6, v7, v25, v26 times the next 64 input bytes; the four
// sums (one per sub-block) times the sub-block scales are added to v0.
// DOTS is for codes of 3 bits or less, DOTSW for any signed byte.
.ifndef NODOT
.macro DOTS scale
    ldp     q27, q28, [x1], #32
    movi    v23.4s, #0
    sdot    v23.4s, v6.16b, v27.16b
    sdot    v23.4s, v7.16b, v28.16b
    ldp     q27, q28, [x1], #32
    sdot    v23.4s, v25.16b, v27.16b
    sdot    v23.4s, v26.16b, v28.16b
    mla     v0.4s, v23.4s, \scale\().4s
.endm
.macro DOTSW scale
    DOTS    \scale
.endm
.else
// Without the dot-product instruction (Cortex-A72, Raspberry Pi 4): widening
// multiplies. With codes up to 7 and inputs up to 127, four products fit a
// 16-bit sum (4 x 889), so they are added in 16 bits and widened once.
.macro DOTS scale
    ldp     q27, q28, [x1], #32
    smull   v23.8h, v6.8b, v27.8b
    smull2  v21.8h, v6.16b, v27.16b
    smlal   v23.8h, v7.8b, v28.8b
    smlal2  v21.8h, v7.16b, v28.16b
    ldp     q27, q28, [x1], #32
    smlal   v23.8h, v25.8b, v27.8b
    smlal2  v21.8h, v25.16b, v27.16b
    smlal   v23.8h, v26.8b, v28.8b
    smlal2  v21.8h, v26.16b, v28.16b
    saddlp  v23.4s, v23.8h
    saddlp  v21.4s, v21.8h
    addp    v23.4s, v23.4s, v21.4s
    mla     v0.4s, v23.4s, \scale\().4s
.endm
// Full byte codes: every product pair is widened to 32 bits at once.
.macro MULW code, in
    smull   v22.8h, \code\().8b, \in\().8b
    sadalp  v23.4s, v22.8h
    smull2  v22.8h, \code\().16b, \in\().16b
    sadalp  v21.4s, v22.8h
.endm
.macro DOTSW scale
    ldp     q27, q28, [x1], #32
    movi    v23.4s, #0
    movi    v21.4s, #0
    MULW    v6, v27
    MULW    v7, v28
    ldp     q27, q28, [x1], #32
    MULW    v25, v27
    MULW    v26, v28
    addp    v23.4s, v23.4s, v21.4s
    mla     v0.4s, v23.4s, \scale\().4s
.endm
.endif

.macro TAIL                             // mins in v20, factors in s16 (codes) and s17 (mins)
    sxtl    v6.8h, v20.8b
    sxtl2   v7.8h, v20.16b
    ldp     q25, q26, [x2], #32
    smull   v27.4s, v6.4h, v25.4h
    smlal2  v27.4s, v6.8h, v25.8h
    smlal   v27.4s, v7.4h, v26.4h
    smlal2  v27.4s, v7.8h, v26.8h
    addv    s6, v0.4s
    addv    s7, v27.4s
    scvtf   s6, s6
    scvtf   s7, s7
    fmul    s6, s6, s16
    fmul    s7, s7, s17
    fsub    s6, s6, s7
    ldr     s7, [x3], #4
    fmadd   s24, s6, s7, s24
.endm

.macro GROUP2 scale                     // 16 bytes of 2-bit codes in v1
    and     v6.16b, v1.16b, v31.16b
    ushr    v7.16b, v1.16b, #2
    and     v7.16b, v7.16b, v31.16b
    ushr    v25.16b, v1.16b, #4
    and     v25.16b, v25.16b, v31.16b
    ushr    v26.16b, v1.16b, #6
    DOTS    \scale
.endm

// 2-bit codes; scales and mins of 4 bits each (from GGUF Q2_K). 84 bytes per block.
dot_t2:
    fmov    s24, wzr
1:
.ifdef NODOT
    prfm    pldl1keep, [x0, #640]       // Cortex-A72: ask for the weights ten cache lines ahead
.endif
    ldr     h16, [x0]
    ldr     h17, [x0, #2]
    ldur    q18, [x0, #4]
    and     v19.16b, v18.16b, v30.16b
    ushr    v20.16b, v18.16b, #4
    SCALES  v19
    movi    v0.4s, #0
    ldur    q1, [x0, #20]
    GROUP2  v2
    ldur    q1, [x0, #36]
    GROUP2  v3
    ldur    q1, [x0, #52]
    GROUP2  v4
    ldur    q1, [x0, #68]
    GROUP2  v5
    add     x0, x0, #84
    fcvt    s16, h16
    fcvt    s17, h17
    TAIL
    subs    w4, w4, #1
    b.ne    1b
    fmov    s0, s24
    ret

.macro GROUP3 off, scale                // 16 bytes of low bits, 8 bytes of high bits
    ldur    q1, [x0, #\off]
    ldur    d18, [x0, #(\off + 16)]
    and     v21.8b, v18.8b, v30.8b
    ushr    v22.8b, v18.8b, #4
    zip1    v21.16b, v21.16b, v22.16b
    shl     v21.16b, v21.16b, #2        // the high bit of slot k is now bit k+2
    and     v6.16b, v1.16b, v31.16b
    and     v22.16b, v21.16b, v29.16b
    orr     v6.16b, v6.16b, v22.16b
    ushr    v7.16b, v1.16b, #2
    and     v7.16b, v7.16b, v31.16b
    ushr    v22.16b, v21.16b, #1
    and     v22.16b, v22.16b, v29.16b
    orr     v7.16b, v7.16b, v22.16b
    ushr    v25.16b, v1.16b, #4
    and     v25.16b, v25.16b, v31.16b
    ushr    v22.16b, v21.16b, #2
    and     v22.16b, v22.16b, v29.16b
    orr     v25.16b, v25.16b, v22.16b
    ushr    v26.16b, v1.16b, #6
    ushr    v22.16b, v21.16b, #3
    and     v22.16b, v22.16b, v29.16b
    orr     v26.16b, v26.16b, v22.16b
    DOTS    \scale
.endm

// 3-bit codes 0..7 standing for -4..3, signed byte scales (from GGUF Q3_K).
// The "-4" is handled as a min of 4 * scale. 114 bytes per block.
dot_t3:
    fmov    s24, wzr
1:
.ifdef NODOT
    prfm    pldl1keep, [x0, #640]       // a block of this type is 114 bytes: two lines
    prfm    pldl1keep, [x0, #704]
.endif
    ldr     h16, [x0]
    ldur    q19, [x0, #2]
    shl     v20.16b, v19.16b, #2
    SCALES  v19
    movi    v0.4s, #0
    GROUP3  18, v2
    GROUP3  42, v3
    GROUP3  66, v4
    GROUP3  90, v5
    add     x0, x0, #114
    fcvt    s16, h16
    fmov    s17, s16
    TAIL
    subs    w4, w4, #1
    b.ne    1b
    fmov    s0, s24
    ret

.macro GROUP8 scale                     // 64 codes, one byte each, at x5
    ldp     q6, q7, [x5], #32
    ldp     q25, q26, [x5], #32
    DOTSW   \scale
.endm

// One byte per code, byte scales and mins, float factors (from GGUF Q4_K,
// Q5_K, Q6_K and IQ4_XS). 296 bytes per block.
dot_t8:
    fmov    s24, wzr
1:  ldr     s16, [x0]
    ldr     s17, [x0, #4]
    ldur    q19, [x0, #8]
    ldur    q20, [x0, #24]
    add     x5, x0, #40
    SCALES  v19
    movi    v0.4s, #0
    GROUP8  v2
    GROUP8  v3
    GROUP8  v4
    GROUP8  v5
    mov     x0, x5
    TAIL
    subs    w4, w4, #1
    b.ne    1b
    fmov    s0, s24
    ret

.macro GROUP4N off, scale               // 32 bytes: 64 four-bit numbers of the value table in v8
    ldur    q1, [x0, #\off]
    ldur    q18, [x0, #(\off + 16)]
    and     v6.16b, v1.16b, v30.16b
    ushr    v7.16b, v1.16b, #4
    and     v25.16b, v18.16b, v30.16b
    ushr    v26.16b, v18.16b, #4
    tbl     v6.16b, {v8.16b}, v6.16b
    tbl     v7.16b, {v8.16b}, v7.16b
    tbl     v25.16b, {v8.16b}, v25.16b
    tbl     v26.16b, {v8.16b}, v26.16b
    DOTSW   \scale
.endm

// 4-bit codes that select one of 16 fixed values, signed byte scales, no
// mins (from GGUF IQ4_XS). 146 bytes per block. Also clobbers v8.
dot_t4n:
    adr     x5, kv_iq4
    ldr     q8, [x5]
    fmov    s24, wzr
1:  ldr     h16, [x0]
    ldur    q19, [x0, #2]
    movi    v20.16b, #0
    SCALES  v19
    movi    v0.4s, #0
    GROUP4N 18, v2
    GROUP4N 50, v3
    GROUP4N 82, v4
    GROUP4N 114, v5
    add     x0, x0, #146
    fcvt    s16, h16
    fmov    s17, wzr
    TAIL
    subs    w4, w4, #1
    b.ne    1b
    fmov    s0, s24
    ret
    .balign 16
kv_iq4:
    .byte   -127, -104, -83, -65, -49, -35, -22, -10, 1, 13, 25, 38, 53, 69, 89, 113

// kernel_for: w17 = matrix type. Returns x8 = its row kernel. Clobbers x7.
kernel_for:
    adr     x8, dot_t2
    adr     x7, dot_t3
    cmp     w17, #3
    csel    x8, x7, x8, eq
    adr     x7, dot_t4n
    cmp     w17, #4
    csel    x8, x7, x8, eq
    adr     x7, dot_t8
    cmp     w17, #8
    csel    x8, x7, x8, eq
    ret

// mm_job: w0 = core. Each working core takes its share of the rows of the
// matrix described by the V_MM variables.
mm_job:
    stp     x29, x30, [sp, #-16]!
    ldr     w9, [x28, #V_MMROWS]
    ldr     w12, [x28, #V_NCORES]
    cmp     w0, w12
    b.hs    2f
    mul     w10, w9, w0
    udiv    w10, w10, w12               // first row of this core
    add     w11, w0, #1
    mul     w11, w9, w11
    udiv    w11, w11, w12
    subs    w11, w11, w10               // number of rows
    b.eq    2f
    ldr     w12, [x28, #V_MMRB]
    ldr     x13, [x28, #V_MMROW]
    umull   x14, w10, w12
    add     x13, x13, x14
    ldr     x14, [x28, #V_MMOUT]
    add     x14, x14, x10, lsl #2
    ldr     x15, [x28, #V_MMX]
    ldr     w16, [x28, #V_MMNB]
    ldr     w17, [x28, #V_MMTYPE]
    movi    v31.16b, #3
    movi    v30.16b, #15
    movi    v29.16b, #4
    bl      kernel_for
1:  mov     x0, x13
    mov     x1, x15
    add     x2, x15, #X_BSUM
    add     x3, x15, #X_DXS
    mov     w4, w16
    blr     x8
    str     s0, [x14], #4
    add     x13, x13, x12
    subs    w11, w11, #1
    b.ne    1b
2:  ldp     x29, x30, [sp], #16
    ret

// matmul: x0 = matrix descriptor, x1 = bytes to add to its position (which
// expert), x2 = output floats, x3 = kernel input made by quant. All cores.
matmul:
    stp     x29, x30, [sp, #-16]!
    ldr     x4, [x0, #D_OFF]
    add     x4, x4, x1
    ldr     x5, [x28, #V_MODEL]
    add     x4, x4, x5
    str     x4, [x28, #V_MMROW]
    str     x2, [x28, #V_MMOUT]
    str     x3, [x28, #V_MMX]
    ldr     w4, [x0, #D_ROWS]
    str     w4, [x28, #V_MMROWS]
    ldr     w4, [x0, #D_RB]
    str     w4, [x28, #V_MMRB]
    ldr     w4, [x0, #D_COLS]
    lsr     w4, w4, #8
    str     w4, [x28, #V_MMNB]
    ldr     w4, [x0, #D_TYPE]
    str     w4, [x28, #V_MMTYPE]
    adr     x0, mm_job
    bl      run_job
    ldp     x29, x30, [sp], #16
    ret

// ---------------------------------------------------------------- attention

// kv_slot: where this layer keeps keys and values.
// Returns x22 = keys of position 0, x21 = bytes per position, x23 = distance
// from a key to its value, x19 = keys of the current position, x20 = its values.
kv_slot:
    ldr     w0, [x26, #H_NKV]
    ldr     w1, [x26, #H_HDIM]
    add     w1, w1, #4                  // a head in the cache: its scale, then one byte per number
    mul     w21, w0, w1
    ldr     w1, [x26, #H_NCTX]
    umull   x23, w1, w21
    ldr     x22, [x28, #V_KV]
    lsl     x2, x24, #1
    madd    x22, x2, x23, x22
    ldr     w2, [x28, #V_POS]
    umull   x2, w2, w21
    add     x19, x22, x2
    add     x20, x19, x23
    ret

// heads_norm_rope: x0 = vectors of all heads, w1 = number of heads, x2 = file
// position of the norm weights. Normalises each head and rotates it for the
// current position.
heads_norm_rope:
    stp     x29, x30, [sp, #-48]!
    stp     x19, x20, [sp, #16]
    stp     x21, x22, [sp, #32]
    mov     x19, x0
    mov     w20, w1
    add     x21, x26, x2
    ldr     w0, [x28, #V_POS]
    ldr     w1, [x26, #H_HDIM]
    umull   x0, w0, w1
    ldr     x22, [x26, #H_ROPE]
    add     x22, x26, x22
    add     x22, x22, x0, lsl #2
1:  mov     x0, x19
    mov     x1, x21
    mov     x2, x19
    ldr     w3, [x26, #H_HDIM]
    bl      rmsnorm
    mov     x0, x19
    mov     x1, x22
    ldr     w2, [x26, #H_HDIM]
    bl      rope
.ifndef DEMO_SELF
    mov     x0, x19                     // and by the positions that trimming has dropped (see trim)
    adr     x1, ropeskip
    ldr     w2, [x26, #H_HDIM]
    bl      rope
.endif
    ldr     w0, [x26, #H_HDIM]
    add     x19, x19, x0, lsl #2
    subs    w20, w20, #1
    b.ne    1b
    ldp     x21, x22, [sp, #32]
    ldp     x19, x20, [sp, #16]
    ldp     x29, x30, [sp], #48
    ret

// The key/value cache holds one byte per number. A head's vector is stored as
// its scale (float, largest magnitude / 127) followed by the rounded numbers.
// Measured with tools/seqeval.py: no loss against a float cache.

// pack_heads: x0 = float vectors of all key/value heads, x1 = their place in the cache.
pack_heads:
    ldr     w6, [x26, #H_NKV]
    ldr     w7, [x26, #H_HDIM]
1:  movi    v0.4s, #0                   // largest magnitude of this head
    mov     x3, x0
    mov     w4, w7
2:  ldr     q1, [x3], #16
    fabs    v1.4s, v1.4s
    fmax    v0.4s, v0.4s, v1.4s
    subs    w4, w4, #4
    b.ne    2b
    fmaxv   s0, v0.4s
    mov     w5, #127
    scvtf   s1, w5
    fdiv    s2, s0, s1
    str     s2, [x1], #4                // scale
    fdiv    s3, s1, s0
    fcmp    s0, #0.0
    fmov    s4, wzr
    fcsel   s3, s4, s3, eq              // an all-zero vector stays zero
    dup     v3.4s, v3.s[0]
    mov     w4, w7
3:  ldr     q1, [x0], #16
    fmul    v1.4s, v1.4s, v3.4s
    fcvtns  v1.4s, v1.4s
    sqxtn   v1.4h, v1.4s
    sqxtn   v1.8b, v1.8h
    str     s1, [x1], #4
    subs    w4, w4, #4
    b.ne    3b
    subs    w6, w6, #1
    b.ne    1b
    ret

// 16 bytes at x1 -> 16 floats in v4, v3, v5, v2. x1 moves on.
.macro BYTES16
    ldr     q2, [x1], #16
    sxtl    v3.8h, v2.8b
    sxtl2   v2.8h, v2.16b
    sxtl    v4.4s, v3.4h
    sxtl2   v3.4s, v3.8h
    sxtl    v5.4s, v2.4h
    sxtl2   v2.4s, v2.8h
    scvtf   v4.4s, v4.4s
    scvtf   v3.4s, v3.4s
    scvtf   v5.4s, v5.4s
    scvtf   v2.4s, v2.4s
.endm

// fdot8: x0 = float vector, x1 = byte vector, w2 = length (multiple of 16). Returns s0.
fdot8:
    movi    v0.4s, #0
    movi    v1.4s, #0
1:  BYTES16
    ldp     q6, q7, [x0], #32
    fmla    v0.4s, v4.4s, v6.4s
    fmla    v1.4s, v3.4s, v7.4s
    ldp     q6, q7, [x0], #32
    fmla    v0.4s, v5.4s, v6.4s
    fmla    v1.4s, v2.4s, v7.4s
    subs    w2, w2, #16
    b.ne    1b
    fadd    v0.4s, v0.4s, v1.4s
    faddp   v0.4s, v0.4s, v0.4s
    faddp   s0, v0.2s
    ret

// faxpy8: x0 = float destination, x1 = byte vector, s0 = factor, w2 = length (multiple of 16).
faxpy8:
    dup     v0.4s, v0.s[0]
1:  BYTES16
    ldp     q6, q7, [x0]
    fmla    v6.4s, v4.4s, v0.4s
    fmla    v7.4s, v3.4s, v0.4s
    stp     q6, q7, [x0], #32
    ldp     q6, q7, [x0]
    fmla    v6.4s, v5.4s, v0.4s
    fmla    v7.4s, v2.4s, v0.4s
    stp     q6, q7, [x0], #32
    subs    w2, w2, #16
    b.ne    1b
    ret

// attend: every head looks at all positions so far. Result: W_ATT.
// The query heads that share one key/value head are done together, position
// by position, so the stored keys and values are read once instead of once
// per query head. Each core takes its share of the key/value heads.
// Needs x21-x23 from kv_slot; they are handed to the cores in V_AT*.
attend:
    stp     x29, x30, [sp, #-16]!
    str     x22, [x28, #V_ATK]
    str     x21, [x28, #V_ATSTEP]
    str     x23, [x28, #V_ATV]
    adr     x0, attend_job
    bl      run_job
    ldp     x29, x30, [sp], #16
    ret

// attend_job: w0 = core.
attend_job:
    stp     x29, x30, [sp, #-112]!
    stp     x19, x20, [sp, #16]
    stp     x21, x22, [sp, #32]
    stp     x23, x24, [sp, #48]
    stp     x25, x26, [sp, #64]
    stp     x27, x28, [sp, #80]
    stp     d8, d9, [sp, #96]
    ldr     x26, [x28, #V_MODEL]
    ldr     x27, [x28, #V_WORK]
    ldr     w9, [x26, #H_NKV]
    ldr     w12, [x28, #V_NCORES]
    cmp     w0, w12
    b.hs    9f
    mul     w19, w9, w0
    udiv    w19, w19, w12               // first key/value head of this core
    add     w10, w0, #1
    mul     w10, w9, w10
    udiv    w20, w10, w12               // the one behind its last
    add     x25, x27, #W_SCORE          // this core's score table: one row of n_ctx floats per query head
    add     x25, x25, x0, lsl #18
    ldr     w0, [x26, #H_NHEAD]
    udiv    w24, w0, w9                 // query heads per key/value head
1:  cmp     w19, w20
    b.hs    9f
    ldr     w1, [x26, #H_HDIM]
    add     w1, w1, #4
    mul     w0, w19, w1
    ldr     x22, [x28, #V_ATK]
    add     x22, x22, x0                // keys of this head, position 0
    ldr     s8, [x26, #H_ASCALE]
    mov     w23, #0                     // position
2:  mov     w21, #0                     // query head inside the group
3:  mul     w0, w19, w24
    add     w0, w0, w21                 // query head
    ldr     w2, [x26, #H_HDIM]
    mul     w0, w0, w2
    add     x0, x27, x0, lsl #2
    add     x0, x0, #W_Q
    ldr     x1, [x28, #V_ATSTEP]
    umull   x1, w23, w1
    add     x1, x22, x1
    ldr     s9, [x1], #4                // the key's scale
    bl      fdot8
    fmul    s0, s0, s9
    fmul    s0, s0, s8
    ldr     w0, [x26, #H_NCTX]
    mul     w0, w0, w21
    add     x0, x25, x0, lsl #2
    str     s0, [x0, x23, lsl #2]
    add     w21, w21, #1
    cmp     w21, w24
    b.lo    3b
    add     w23, w23, #1
    ldr     w0, [x28, #V_POS]
    cmp     w23, w0
    b.ls    2b
    mov     w21, #0                     // per query head: scores to weights that add up to 1
4:  ldr     w0, [x26, #H_NCTX]
    mul     w0, w0, w21
    add     x22, x25, x0, lsl #2        // its row of scores (x22 is free again)
    LDI     w0, 0xff800000
    fmov    s9, w0
    mov     w23, #0
5:  ldr     s0, [x22, x23, lsl #2]
    fmax    s9, s9, s0
    add     w23, w23, #1
    ldr     w0, [x28, #V_POS]
    cmp     w23, w0
    b.ls    5b
    fmov    s8, wzr
    mov     w23, #0
6:  ldr     s0, [x22, x23, lsl #2]
    fsub    s0, s0, s9
    bl      expf
    str     s0, [x22, x23, lsl #2]
    fadd    s8, s8, s0
    add     w23, w23, #1
    ldr     w0, [x28, #V_POS]
    cmp     w23, w0
    b.ls    6b
    fmov    s0, #1.0
    fdiv    s8, s0, s8
    mov     w23, #0
7:  ldr     s0, [x22, x23, lsl #2]
    fmul    s0, s0, s8
    str     s0, [x22, x23, lsl #2]
    add     w23, w23, #1
    ldr     w0, [x28, #V_POS]
    cmp     w23, w0
    b.ls    7b
    mul     w0, w19, w24                // its result starts at zero
    add     w0, w0, w21
    ldr     w1, [x26, #H_HDIM]
    mul     w0, w0, w1
    add     x0, x27, x0, lsl #2
    add     x0, x0, #W_ATT
    bl      vzero
    add     w21, w21, #1
    cmp     w21, w24
    b.lo    4b
    ldr     w1, [x26, #H_HDIM]          // values: each position once, added to every query head's result
    add     w1, w1, #4
    mul     w0, w19, w1
    ldr     x22, [x28, #V_ATK]
    ldr     x2, [x28, #V_ATV]
    add     x22, x22, x2
    add     x22, x22, x0                // values of this head, position 0
    mov     w23, #0
8:  mov     w21, #0
81: mul     w0, w19, w24
    add     w0, w0, w21
    ldr     w2, [x26, #H_HDIM]
    mul     w0, w0, w2
    add     x0, x27, x0, lsl #2
    add     x0, x0, #W_ATT
    ldr     x1, [x28, #V_ATSTEP]
    umull   x1, w23, w1
    add     x1, x22, x1
    ldr     w3, [x26, #H_NCTX]
    mul     w3, w3, w21
    add     x3, x25, x3, lsl #2
    ldr     s0, [x3, x23, lsl #2]
    ldr     s1, [x1], #4                // the value's scale
    fmul    s0, s0, s1
    bl      faxpy8
    add     w21, w21, #1
    cmp     w21, w24
    b.lo    81b
    add     w23, w23, #1
    ldr     w0, [x28, #V_POS]
    cmp     w23, w0
    b.ls    8b
    add     w19, w19, #1
    b       1b
9:  ldp     d8, d9, [sp, #96]
    ldp     x27, x28, [sp, #80]
    ldp     x25, x26, [sp, #64]
    ldp     x23, x24, [sp, #48]
    ldp     x21, x22, [sp, #32]
    ldp     x19, x20, [sp, #16]
    ldp     x29, x30, [sp], #112
    ret

// attn_block: the attention half of the current layer.
attn_block:
    stp     x29, x30, [sp, #-64]!
    stp     x19, x20, [sp, #16]
    stp     x21, x22, [sp, #32]
    str     x23, [sp, #48]
    mov     x0, x27
    ldr     x1, [x25, #L_ANORM]
    add     x1, x26, x1
    add     x2, x27, #W_XN
    ldr     w3, [x26, #H_NEMBD]
    bl      rmsnorm
    add     x0, x27, #W_XN
    ldr     w1, [x26, #H_NEMBD]
    add     x2, x27, #W_XA
    bl      quant
    bl      kv_slot
    add     x0, x25, #L_Q
    mov     x1, #0
    add     x2, x27, #W_Q
    add     x3, x27, #W_XA
    bl      matmul
    add     x0, x25, #L_K
    mov     x1, #0
    add     x2, x27, #W_TMP
    add     x3, x27, #W_XA
    bl      matmul
    add     x0, x25, #L_V
    mov     x1, #0
    add     x2, x27, #W_FY
    add     x3, x27, #W_XA
    bl      matmul
    add     x0, x27, #W_Q
    ldr     w1, [x26, #H_NHEAD]
    ldr     x2, [x25, #L_QNORM]
    bl      heads_norm_rope
    add     x0, x27, #W_TMP
    ldr     w1, [x26, #H_NKV]
    ldr     x2, [x25, #L_KNORM]
    bl      heads_norm_rope
    add     x0, x27, #W_TMP             // keys and values go into the cache in 8 bits
    mov     x1, x19
    bl      pack_heads
    add     x0, x27, #W_FY
    mov     x1, x20
    bl      pack_heads
    bl      attend
    add     x0, x27, #W_ATT
    ldr     w1, [x26, #H_NHEAD]
    ldr     w2, [x26, #H_HDIM]
    mul     w1, w1, w2
    add     x2, x27, #W_XB
    bl      quant
    add     x0, x25, #L_O
    mov     x1, #0
    add     x2, x27, #W_TMP
    add     x3, x27, #W_XB
    bl      matmul
    mov     x0, x27                     // hidden += result
    add     x1, x27, #W_TMP
    fmov    s0, #1.0
    ldr     w2, [x26, #H_NEMBD]
    bl      faxpy
    ldr     x23, [sp, #48]
    ldp     x21, x22, [sp, #32]
    ldp     x19, x20, [sp, #16]
    ldp     x29, x30, [sp], #64
    ret

// ---------------------------------------------------------------- feed-forward

// silu_mul: x0 = gate values (changed in place), x1 = up values, w2 = length.
// gate = gate / (1 + e^-gate) * up.
silu_mul:
    stp     x29, x30, [sp, #-48]!
    stp     x19, x20, [sp, #16]
    str     x21, [sp, #32]
    mov     x19, x0
    mov     x20, x1
    mov     w21, w2
1:  ldr     s0, [x19]
    fneg    s0, s0
    bl      expf
    fmov    s1, #1.0
    fadd    s0, s0, s1
    ldr     s2, [x19]
    fdiv    s2, s2, s0
    ldr     s3, [x20], #4
    fmul    s2, s2, s3
    str     s2, [x19], #4
    subs    w21, w21, #1
    b.ne    1b
    ldr     x21, [sp, #32]
    ldp     x19, x20, [sp, #16]
    ldp     x29, x30, [sp], #48
    ret

// route: choose the experts for this token. Fills W_SEL with their numbers
// (w20 of them, most important first) and their weights, which add up to 1.
// A dense model has one expert with weight 1.
route:
    stp     x29, x30, [sp, #-48]!
    stp     x19, x21, [sp, #16]
    stp     d8, d9, [sp, #32]
    add     x19, x27, #W_SEL
    ldr     w0, [x26, #H_NEXP]
    cmp     w0, #1
    b.hi    1f
    mov     w20, #1
    str     wzr, [x19]
    fmov    s0, #1.0
    str     s0, [x19, #64]
    b       9f
1:  mov     w21, #0                     // score of every expert = router row . input
2:  ldr     x0, [x25, #L_ROUTER]
    add     x0, x26, x0
    ldr     w2, [x26, #H_NEMBD]
    umull   x1, w21, w2
    add     x0, x0, x1, lsl #2
    add     x1, x27, #W_XN
    bl      fdot
    add     x9, x27, #W_RLOG
    str     s0, [x9, x21, lsl #2]
    add     w21, w21, #1
    ldr     w0, [x26, #H_NEXP]
    cmp     w21, w0
    b.lo    2b
    ldr     w20, [x28, #V_NUSED]        // take the best ones, one at a time
    mov     w21, #0
    LDI     w12, 0xff800000
3:  add     x9, x27, #W_RLOG
    ldr     w0, [x26, #H_NEXP]
    fmov    s0, w12
    mov     w1, #0
    mov     w2, #0
4:  ldr     s1, [x9, x1, lsl #2]
    fcmp    s1, s0
    csel    w2, w1, w2, gt
    fcsel   s0, s1, s0, gt
    add     w1, w1, #1
    cmp     w1, w0
    b.lo    4b
    str     w2, [x19, x21, lsl #2]
    str     w12, [x9, x2, lsl #2]       // taken: cannot win again
    cmp     w21, #0
    b.ne    5f
    fmov    s8, s0                      // best score, for the weights
5:  fsub    s0, s0, s8
    bl      expf
    add     x10, x19, #64
    str     s0, [x10, x21, lsl #2]
    add     w21, w21, #1
    cmp     w21, w20
    b.lo    3b
    fmov    s9, wzr                     // weights: e^(score - best), scaled to sum 1
    mov     w21, #0
    add     x10, x19, #64
6:  ldr     s0, [x10, x21, lsl #2]
    fadd    s9, s9, s0
    add     w21, w21, #1
    cmp     w21, w20
    b.lo    6b
    mov     w21, #0
7:  ldr     s0, [x10, x21, lsl #2]
    fdiv    s0, s0, s9
    str     s0, [x10, x21, lsl #2]
    add     w21, w21, #1
    cmp     w21, w20
    b.lo    7b
9:  ldp     d8, d9, [sp, #32]
    ldp     x19, x21, [sp, #16]
    ldp     x29, x30, [sp], #48
    ret

// ffn_block: the feed-forward half of the current layer.
ffn_block:
    stp     x29, x30, [sp, #-48]!
    stp     x19, x20, [sp, #16]
    stp     x21, x22, [sp, #32]
    mov     x0, x27
    ldr     x1, [x25, #L_FNORM]
    add     x1, x26, x1
    add     x2, x27, #W_XN
    ldr     w3, [x26, #H_NEMBD]
    bl      rmsnorm
    bl      route                       // w20 = number of experts to run
    add     x0, x27, #W_XN              // gate and up of every expert read the same input
    ldr     w1, [x26, #H_NEMBD]
    add     x2, x27, #W_XA
    bl      quant
    add     x0, x27, #W_FY
    ldr     w1, [x26, #H_NEMBD]
    bl      vzero
    mov     w21, #0
1:  add     x9, x27, #W_SEL
.ifndef ALLRAM
.ifdef EXPERT_MAP
    ldr     w19, [x28, #V_ELOADED]
.endif
    ldr     w1, [x9, x21, lsl #2]       // fetch this expert from the card if it is not in RAM yet
    mov     w0, w24
    bl      load_expert
    add     x9, x27, #W_SEL
.endif
.ifdef EXPERT_MAP
.ifdef ALLRAM
    mov     w2, #0
.else
    ldr     w2, [x28, #V_ELOADED]       // show it on the map: 1 = it was just read from the card
    sub     w2, w2, w19
.endif
    ldr     w1, [x9, x21, lsl #2]
    mov     w0, w24
    bl      map_hit
    add     x9, x27, #W_SEL
.endif
    ldr     w0, [x9, x21, lsl #2]
    ldr     x1, [x25, #L_STRIDE]
    mul     x22, x0, x1                 // where this expert's matrices are
    add     x0, x25, #L_GATE
    mov     x1, x22
    add     x2, x27, #W_FG
    add     x3, x27, #W_XA
    bl      matmul
    add     x0, x25, #L_UP
    mov     x1, x22
    add     x2, x27, #W_FU
    add     x3, x27, #W_XA
    bl      matmul
    add     x0, x27, #W_FG
    add     x1, x27, #W_FU
    ldr     w2, [x26, #H_NFF]
    bl      silu_mul
    add     x0, x27, #W_FG
    ldr     w1, [x26, #H_NFF]
    add     x2, x27, #W_XB
    bl      quant
    add     x0, x25, #L_DOWN
    mov     x1, x22
    add     x2, x27, #W_TMP
    add     x3, x27, #W_XB
    bl      matmul
    add     x0, x27, #W_FY              // sum += weight * result
    add     x1, x27, #W_TMP
    add     x9, x27, #W_SEL
    add     x9, x9, #64
    ldr     s0, [x9, x21, lsl #2]
    ldr     w2, [x26, #H_NEMBD]
    bl      faxpy
    add     w21, w21, #1
    cmp     w21, w20
    b.lo    1b
    mov     x0, x27                     // hidden += sum
    add     x1, x27, #W_FY
    fmov    s0, #1.0
    ldr     w2, [x26, #H_NEMBD]
    bl      faxpy
    ldp     x21, x22, [sp, #32]
    ldp     x19, x20, [sp, #16]
    ldp     x29, x30, [sp], #48
    ret

// ---------------------------------------------------------------- one token

// embed: w0 = token. Hidden state = its row of the embedding matrix.
// The row is stored quantized like every other matrix row. To unpack it, the
// row kernel is run once per weight on an input that is 1 at that weight and
// 0 elsewhere: the "dot product" is then the weight itself. That costs about
// as much as one small matrix row and needs no unpacking code of its own.
embed:
    stp     x29, x30, [sp, #-64]!
    stp     x19, x20, [sp, #16]
    stp     x21, x22, [sp, #32]
    stp     x23, x24, [sp, #48]
    mov     w0, w0
    ldr     x19, [x26, #H_EMBD + D_OFF]
    add     x19, x26, x19
    ldr     w1, [x26, #H_EMBD + D_RB]
    mul     x2, x0, x1
    add     x19, x19, x2                // the row
    ldr     w22, [x26, #H_EMBD + D_COLS]
    lsr     w2, w22, #8
    udiv    w20, w1, w2                 // bytes per block
    ldr     w17, [x26, #H_EMBD + D_TYPE]
    bl      kernel_for
    mov     x24, x8
    add     x23, x27, #W_XB             // a kernel input of one block, all zero, scale 1
    mov     x0, x23
    mov     w1, #64
    bl      vzero
    add     x0, x23, #X_BSUM
    mov     w1, #8
    bl      vzero
    fmov    s0, #1.0
    add     x0, x23, #X_DXS
    str     s0, [x0]
    movi    v31.16b, #3
    movi    v30.16b, #15
    movi    v29.16b, #4
    mov     w21, #0                     // weight number
1:  and     w9, w21, #0xff              // its place in the interleaved block
    and     w10, w9, #0xc0              // group
    ubfx    w11, w9, #4, #2             // sub-block j
    ubfx    w12, w9, #2, #2             // k
    and     w13, w9, #3                 // t
    add     w10, w10, w12, lsl #4
    add     w10, w10, w11, lsl #2
    add     w10, w10, w13               // 16k + 4j + t inside the group
    lsr     w11, w9, #4                 // sub-block of the block
    mov     w12, #1
    strb    w12, [x23, x10]
    add     x13, x23, #X_BSUM
    strh    w12, [x13, x11, lsl #1]
    lsr     w0, w21, #8
    umull   x0, w0, w20
    add     x0, x19, x0
    mov     x1, x23
    add     x2, x23, #X_BSUM
    add     x3, x23, #X_DXS
    mov     w4, #1
    stp     x10, x11, [sp, #-16]!
    blr     x24
    ldp     x10, x11, [sp], #16
    str     s0, [x27, x21, lsl #2]
    strb    wzr, [x23, x10]
    add     x13, x23, #X_BSUM
    strh    wzr, [x13, x11, lsl #1]
    add     w21, w21, #1
    cmp     w21, w22
    b.lo    1b
    ldp     x23, x24, [sp, #48]
    ldp     x21, x22, [sp, #32]
    ldp     x19, x20, [sp, #16]
    ldp     x29, x30, [sp], #64
    ret

// eng_forward: w0 = token. Adds it to the context. Afterwards the hidden state
// (W_HID) describes what should come next.
eng_forward:
    stp     x29, x30, [sp, #-48]!
    stp     x24, x25, [sp, #16]
    stp     x26, x27, [sp, #32]
    ldr     x26, [x28, #V_MODEL]
    ldr     x27, [x28, #V_WORK]
    bl      embed
    ldr     x25, [x26, #H_LAYERS]
    add     x25, x26, x25
    mov     w24, #0
2:  bl      attn_block
    bl      ffn_block
.ifdef EXPERT_MAP
    bl      map_tick                    // the expert map fades
.endif
.ifndef DEMO_SELF
    ldr     x0, [x28, #V_HOOK]          // the chat looks at the keyboard between layers while
    cbz     x0, 3f                      // it runs typed text through the model
    blr     x0
.endif
3:  add     x25, x25, #LAYER_REC
    add     w24, w24, #1
    ldr     w0, [x26, #H_NLAYER]
.ifndef LEAN
    ldr     w1, [x28, #V_DBGLAYERS]     // (test hook: run only some layers)
    cmp     w1, #0
    csel    w0, w0, w1, eq
.endif
    cmp     w24, w0
    b.lo    2b
    ldr     w0, [x28, #V_POS]
    add     w0, w0, #1
    str     w0, [x28, #V_POS]
    ldp     x26, x27, [sp, #32]
    ldp     x24, x25, [sp, #16]
    ldp     x29, x30, [sp], #48
    ret

// eng_logits: scores of all tokens for the next position, in W_LOGITS.
eng_logits:
    stp     x29, x30, [sp, #-32]!
    stp     x26, x27, [sp, #16]
    ldr     x26, [x28, #V_MODEL]
    ldr     x27, [x28, #V_WORK]
    mov     x0, x27
    ldr     x1, [x26, #H_OUTNORM]
    add     x1, x26, x1
    add     x2, x27, #W_XN
    ldr     w3, [x26, #H_NEMBD]
    bl      rmsnorm
    add     x0, x27, #W_XN
    ldr     w1, [x26, #H_NEMBD]
    add     x2, x27, #W_XA
    bl      quant
    add     x0, x26, #H_HEAD
    mov     x1, #0
    add     x2, x27, #W_LOGITS
    add     x3, x27, #W_XA
    bl      matmul
    ldp     x26, x27, [sp, #16]
    ldp     x29, x30, [sp], #32
    ret

// eng_argmax: returns w0 = token with the highest score. Clobbers x1-x4, s0, s1.
eng_argmax:
    ldr     x1, [x28, #V_MODEL]
    ldr     w2, [x1, #H_NVOCAB]
    ldr     x1, [x28, #V_WORK]
    add     x1, x1, #W_LOGITS
    ldr     s0, [x1]
    mov     w0, #0
    mov     w3, #1
1:  ldr     s1, [x1, x3, lsl #2]
    fcmp    s1, s0
    csel    w0, w3, w0, gt
    fcsel   s0, s1, s0, gt
    add     w3, w3, #1
    cmp     w3, w2
    b.lo    1b
    ret
