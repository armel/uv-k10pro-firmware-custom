/* Copyright 2026 Johan Denoyer (F4WAT) - https://github.com/jdenoy
 * Derived in part from Armel F4HWN's paged overlay link scripts.
 *
 * HF paged overlay: a resident root (bit-bang Si4732 driver, receiver engine,
 * key loop, shared state) plus code leaves (screen, controls)
 * swapped into the window. Leaf .data/.bss stay in the root region so leaf
 * state persists. */
APP_VMA       = DEFINED(APP_VMA) ? APP_VMA : 0x20000280;
APP_LENGTH    = 0x1000;
LEAF_WIN_SIZE = DEFINED(LEAF_WIN_SIZE) ? LEAF_WIN_SIZE : 0x480;
LEAF_WIN_VMA  = APP_VMA + APP_LENGTH - LEAF_WIN_SIZE;

ENTRY(app_main)

MEMORY { APP (rwx) : ORIGIN = APP_VMA, LENGTH = APP_LENGTH }

SECTIONS {
    .app APP_VMA : {
        KEEP(*(.text.entry))
        EXCLUDE_FILE(*leaf*.o) *(.text .text.*)
        EXCLUDE_FILE(*leaf*.o) *(.rodata .rodata.*)
        . = ALIGN(4);
        *(.data .data.*)
        . = ALIGN(4);
        *(.bss .bss.* COMMON)
        . = ALIGN(4);
    } > APP

    __app_end = .;
    PROVIDE(__leaf_win = LEAF_WIN_VMA);   /* the resident loader reads data leaves here */
    ASSERT(__app_end <= LEAF_WIN_VMA, "HF root overlaps the leaf window")
    ASSERT(LEAF_WIN_SIZE % 4 == 0, "LEAF_WIN_SIZE must be a multiple of 4")

    OVERLAY LEAF_WIN_VMA : NOCROSSREFS {
        .leaf0 { *leaf0.o(.text .text.* .rodata .rodata.*) }   /* UI: screen + dec */
        .leaf1 { *leaf1.o(.text .text.* .rodata .rodata.*) }   /* CTL: BW / soft mute / AVC, direct entry, S-meter, config */
        .leaf2 { *leaf2.o(.text .text.* .rodata .rodata.*) }   /* LIST: memories, presets, screen */
        .leaf3 { *leaf3.o(.text .text.* .rodata .rodata.*) }   /* MEM: their keys and storage */
        .leaf4 { *leaf4.o(.text .text.* .rodata .rodata.*) }   /* TUNE: step, band jump */
        .leaf5 { *leaf5.o(.text .text.* .rodata .rodata.*) }   /* CAL: calibration */
        .leaf6 { *leaf6.o(.text .text.* .rodata .rodata.*) }   /* SCOPE: band scope */
        .leaf7 { *leaf7.o(.text .text.* .rodata .rodata.*) }   /* CW: Morse decoder, listening */
        .leaf8 { *leaf8.o(.text .text.* .rodata .rodata.*) }   /* CWUI: its text and keys */
        .leaf9 { *leaf9.o(.text .text.* .rodata .rodata.*) }   /* CWDRAW: its screen */
    } > APP

    /* The memories (240 B, MEM_BYTES in hf_app.h) while LIST or MEM runs: the end of the window. */
    PROVIDE(__mem_buf = LEAF_WIN_VMA + LEAF_WIN_SIZE - 240);
    ASSERT(SIZEOF(.leaf2) <= LEAF_WIN_SIZE - 240, "HF LIST leaf overlaps the memories")
    ASSERT(SIZEOF(.leaf3) <= LEAF_WIN_SIZE - 240, "HF MEM leaf overlaps the memories")

    /DISCARD/ : { *(.ARM.exidx*) *(.ARM.extab*) *(.eh_frame*) *(.comment) *(.note.*) }
}
