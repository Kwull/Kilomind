// Board addresses, shared constants and the layout of the variable block.
//
// Four targets, chosen at assembly time:
//   (default)          Raspberry Pi 5 (BCM2712 + RP1)
//   --defsym PI4=1     Raspberry Pi 4 (BCM2711), real board. So far: the probe
//   --defsym QEMU=1    QEMU raspi4b: the probe with Raspberry Pi 4 addresses
//   --defsym VIRT=1    QEMU virt: Cortex-A76, PSCI, SDHCI and xHCI on PCI. This is
//                      the closest an emulator gets to the Pi 5, and the machine
//                      the inference engine and the terminal are tested on.

.ifdef PI4
.equ MARGIN_R, 64                       // the owner's panel sits a little to the right in its case
.equ QEMU,          1                   // the Pi 4 board shares the emulator's addresses; differences are marked PI4
.endif
.ifdef VIRT
.equ MBOX_BASE,     0
.equ UART_BASE,     0x09000000
.equ FWCFG_BASE,    0x09020000          // QEMU configuration interface (screen setup)
.equ SDHCI_BASE,    0x10000000          // address the program gives the PCI device
.equ XHCI_BASE,     0x10100000          // the same for the USB controller
.equ USB_DMA_OFF,   0                   // the controller sees RAM at its physical addresses
.equ PCI_ECAM,      0x3f000000
.equ MPIDR_SHIFT,   0
.equ RAM_BASE_GB,   1                   // RAM starts at 1 GB, devices are below
.equ BOUNCE_PA,     0x42000000
.equ FB_PA,         0x48000000          // where the test screen lives
.ifndef MODEL_BASE
.equ MODEL_BASE,    0x50000000
.endif
.equ REQ_BASE,      0x44000000          // test requests are loaded here
.else
.equ RAM_BASE_GB,   0
.equ BOUNCE_PA,     0x02000000          // 32 MB mark: scratch RAM for SD reads
.ifdef PI4
// The Pi 4's RAM is not one piece: devices sit just below 4 GB. The model gets
// its own run of addresses ("model view", from MODEL_VGB GB) that the page table
// maps onto RAM GB 0, 1, 2, 4, 5, 6, 7. The model starts 128 MB into GB 0 (the
// program and the SD scratch area are below that), its shared part ends below
// the firmware's memory at 948 MB, and the experts start at the next full GB.
.equ MODEL_VGB,     16
.equ MODEL_BASE,    (MODEL_VGB << 30) + 0x08000000
.equ MODEL_TOP,     (MODEL_VGB + 7) << 30
.equ USB_DMA_OFF,   0                   // the PCIe window for the USB chip is set up 1:1
.else
.equ MODEL_BASE,    0x40000000          // the model is loaded from 1 GB upwards
.endif
.ifdef QEMU
.equ MBOX_BASE,     0xFE00B880
.equ UART_BASE,     0xFE201000
.equ MPIDR_SHIFT,   0                   // Cortex-A72: core number in Aff0
.ifdef PI4
.ifdef PI4EMU
.equ SDHCI_BASE,    0xFE300000          // QEMU's Pi 4 has the card on the first controller
.else
.equ SDHCI_BASE,    0xFE340000          // EMMC2: the SD card slot of the Pi 4
.endif
.equ PCIE4_BASE,    0xFD500000          // PCIe root complex that leads to the VL805 USB controller
.equ BENCH_BASE,    0x40000000          // start the read test at 1 GB
.equ BENCH_SIZE,    0x10000000          // 256 MB per core
.equ BENCH_PASSES,  4
.equ CAL_LOOPS_M,   200
.else
.equ SDHCI_BASE,    0xFE300000          // QEMU puts the SD card on the first controller
.equ BENCH_BASE,    0x04000000
.equ BENCH_SIZE,    0x00800000          // 8 MB per core
.equ BENCH_PASSES,  1
.equ CAL_LOOPS_M,   2                   // calibration loop, millions of iterations
.endif
.else
.equ MBOX_BASE,     0x107C013880
.equ UART_BASE,     0x107D001000        // PL011 on the 3-pin debug connector
.equ SDHCI_BASE,    0x1000FFF000        // SD card slot
.equ SDCFG_BASE,    0x1000FFF400
.equ PCIE_BASE,     0x1000120000        // PCIe root complex that leads to RP1
.equ RP1_BASE,      0x1F00000000
.equ XHCI0_BASE,    0x1F00200000
.equ XHCI1_BASE,    0x1F00300000
.equ USB_DMA_OFF,   0x1000000000        // RP1 sees RAM at this offset (Linux device tree; to be confirmed)
.equ RP1_GPIO2_IO,  0x1F000D8000        // GPIO bank 2 (pins 34..53)
.equ RP1_GPIO2_RIO, 0x1F000E8000
.equ RP1_GPIO2_PAD, 0x1F000F8000
.equ FAN_BIT,       11                  // GPIO45 = bank 2, pin 11
.equ MPIDR_SHIFT,   8                   // Cortex-A76: core number in Aff1
.equ BENCH_BASE,    0x40000000          // start the read test at 1 GB
.equ BENCH_SIZE,    0x10000000          // 256 MB per core
.equ BENCH_PASSES,  4
.equ CAL_LOOPS_M,   200
.endif
.endif

.equ NC_ALIAS,      0x4000000000        // +256 GB: second, uncached view of all RAM
.ifdef VIRT
.equ USB_SCRATCH_PA, 0x46000000         // up to 224 pages the USB controller may ask for, for its own use
.else
.equ USB_SCRATCH_PA, 0x04000000
.endif
.equ STACK_SIZE,    0x4000

// SD card layout written by tools/mkimage.py
.equ TEST_LBA,      0x90000             // header block of the read-test region
.equ TEST_DATA_LBA, TEST_LBA + 8        // pattern blocks start here
.equ TEST_MAGIC,    0x544C3550          // "P5LT"

// ---------------------------------------------------------------- variables
// One block of variables in zeroed RAM; x28 points at it on every core.

.macro VAR name, size                   // 8-byte variables are kept 8-byte aligned
    .if \size >= 8
    .set _voff, (_voff + 7) & ~7
    .endif
    .equ \name, _voff
    .set _voff, _voff + \size
.endm
.set _voff, 0
    VAR V_UART,     8                   // UART base, 0 = no UART output
    VAR V_NCOFF,    8                   // add to a physical address for uncached access
    VAR V_FB,       8                   // framebuffer (uncached view), 0 = no screen yet
    VAR V_FBPA,     8                   // framebuffer physical address
    VAR V_FRQ,      8                   // timer ticks per second
    VAR V_T0,       8                   // timer value at boot
    VAR V_DTB,      8
    VAR V_FAULT_PC, 8                   // where to continue after a fault, 0 = halt
    VAR V_FAULT_SP, 8
    VAR V_JOBFN,    8
    VAR V_JOBSEQ,   8
    VAR V_DONE,     32                  // per core: last finished job number
    VAR V_BBASE,    8                   // memory test: base, stride, size
    VAR V_BSTRIDE,  8
    VAR V_BSIZE,    8
    VAR V_PITCH,    4
    VAR V_BPP,      4                   // bytes per pixel: 2 (RGB565) or 4
    VAR V_W,        4
    VAR V_H,        4
    VAR V_SCALE,    4
    VAR V_COLS,     4
    VAR V_ROWS,     4
    VAR V_CX,       4
    VAR V_CY,       4
    VAR V_FG,       4
    VAR V_FG2,      4
    VAR V_BG,       4
    VAR V_ATTR,     4                   // 0x80 = highlight colour for new text
    VAR V_EL,       4
    VAR V_RAMGB,    4
    VAR V_STAGE,    4
    VAR V_EXCN,     4                   // number of exceptions taken
    VAR V_MBERR,    4
    VAR V_RP1OK,    4
    VAR V_BN,       4                   // memory test: number of cores taking part
    VAR V_BPASS,    4
    VAR V_UP,       4                   // per core: 1 = running
    VAR V_PSCI,     16                  // per core: result of the start call
    VAR V_NCORES,   4                   // cores that share the work: 4, or 1 if one did not start
    VAR V_FANMODE,  4
    VAR V_SDMODE,   4                   // 1 = state left by the firmware, 2 = own init
    VAR V_SDERR,    4
    VAR V_MEMRATE,  4
    // inference engine
    VAR V_POS,      4                   // tokens in the context so far
    VAR V_NUSED,    4                   // experts used per token
    VAR V_MODEL,    8                   // model file in RAM
    VAR V_WORK,     8                   // scratch area behind the model
    VAR V_KV,       8                   // key/value cache
    VAR V_MMROW,    8                   // matrix job: first row, output, row size, rows, blocks, type
    VAR V_MMOUT,    8
    VAR V_MMX,      8
    VAR V_ATK,      8                   // attention job: keys of the layer, bytes per position, distance to the values
    VAR V_ATSTEP,   8
    VAR V_ATV,      8
    VAR V_MMRB,     4
    VAR V_MMROWS,   4
    VAR V_MMNB,     4
    VAR V_MMTYPE,   4
    VAR V_DBGLAYERS, 4                  // tests: stop after this many layers (0 = all)
    VAR V_SDDMA,    4                   // 1 = the SD controller can write into RAM itself
    VAR V_ELOADED,  4                   // experts in RAM so far
    VAR V_ETOTAL,   4                   // experts in the model
    VAR V_BGCUR,    4                   // next expert the idle loader looks at
    // input line
    VAR V_HOOK,     8                   // called between layers while the engine works (0 = nothing to call)
    VAR V_LLEN,     4                   // characters typed so far
    VAR V_FED,      4                   // of these, already run through the model
    VAR V_LPOS,     4                   // context position where the line started
    VAR V_PAL,      4                   // palette draw_cell uses (2 while the logo is drawn)
    VAR V_CURS,     4                   // what the blinking cursor shows now
    VAR V_TOP,      4                   // first text row; the rows above are the header
    VAR V_SHADOW,   24                  // header text on screen: logo, rate
    VAR V_PHASE,    4                   // position of the colour wave in the header
    VAR V_ANIM,     4                   // timer bit seen last by the animation
    VAR V_MNEXT,    8                   // expert map: time of the next fade step
    VAR V_MAPX,     4                   // its top left pixel (x = 0: no map)
    VAR V_MAPY,     4
    VAR V_MCOL,     4                   // layer marker: layer + 1, 0 = none
    VAR V_SELFN,    4                   // length of the file we were started from
    VAR V_MDY,      4                   // expert map: rows and their pitch in pixels
    VAR V_MROWS,    4
    VAR V_MFILL,    4                   // cells lit by the load progress so far
    VAR V_RATE,     4                   // tokens per second of the answer, in tenths
    VAR V_SDUHS,    4                   // 1 = the card runs with 1.8 V signals
    VAR V_SDFUNC,   4                   // its speed mode: 0 = 25 MHz, 1 = 50 MHz, 2 = SDR50, 3 = SDR104
    VAR V_SDKHZ,    4                   // card clock in kHz
    VAR V_SDFAIL,   4                   // why the card is not in a 1.8 V mode: step of sd_init, 10 = card said no, 11 = read errors
    VAR V_SDTUNE,   4                   // failed tuning: reason, blocks tried << 8
    VAR V_SDBASE,   4                   // base clock of the SD controller in kHz, 0 = not known
    VAR V_DEMOT,    8                   // demo typing: time of the next character
    VAR V_DEMOI,    4                   // and its number
    VAR V_RDL,      4                   // 1 while a line is being read
    VAR V_UD0,      4                   // Pi 4 USB bring-up, for the report: link status,
    VAR V_UD1,      4                   // chip id,
    VAR V_UD2,      4                   // xHCI version word
    VAR V_UD3,      4                   // keyboard set-up: the last four steps reached (see USTEP),
    VAR V_UD4,      4                   // the result code of the last command or transfer,
    VAR V_UD5,      4                   // scratchpad pages the controller asked for
    VAR V_KPEND,    4                   // Enter or Backspace typed while the model was busy
    // USB keyboard
    VAR V_XOP,      8                   // controller: operational, runtime, doorbell registers
    VAR V_XRT,      8
    VAR V_XDB,      8
    VAR V_XMEM,     8                   // our structures as the CPU reaches them
    VAR V_XBUS,     8                   // and as the controller reaches them
    VAR V_KLAST,    8                   // last keyboard report
    VAR V_KREPT,    8                   // when the held key repeats next
    VAR V_KFIFO,    16                  // typed characters not fetched yet
    VAR V_XCSZ,     4                   // log2 of the context size
    VAR V_XSLOT,    4
    VAR V_XDCI,     4                   // context number of the keyboard endpoint
    VAR V_XEVT,     4                   // event ring: next entry, expected cycle bit
    VAR V_XCCS,     4
    VAR V_XCMDI,    4                   // next free entry of the command ring
    VAR V_XEP0I,    4                   // and of the control ring
    VAR V_XKBD,     4                   // 1 = a keyboard is running
    VAR V_KHEAD,    4
    VAR V_KTAIL,    4
    VAR V_KREP,     4                   // key that is held down (0 = none) and its modifiers
    VAR V_KREPM,    4
    VAR V_XEP0,     4                   // current device: its control ring and device context in usbmem,
    VAR V_XDCTX,    4
    VAR V_XROUTE,   4                   // the hub port it is on (0 = on a root port),
    VAR V_XTTS,     4                   // and the hub that translates for it (slot, port << 8)
    VAR V_PAD0,     4
    VAR V_LASTC,    4                   // self-talk demo: last character written
    VAR V_RNG,      8                   // and its random number state
    VAR V_QN,       4                   // openings of the questions of this dialog: how many,
    VAR V_QBAN,     64                  // and their first tokens
.equ QBAN_MAX, 16
.equ VARS_SIZE, _voff
