/* Linker script for building DOOM64-RE with modern GCC (replaces the SDK spec/makerom).
   Layout mirrors the original spec: code, mem_heap, audio_heap, cfb, then raw WAD data. */
OUTPUT_ARCH(mips)
ENTRY(__start)

MEMORY {
    rom (R)   : ORIGIN = 0, LENGTH = 64M
    ram (RWX) : ORIGIN = 0x80000400, LENGTH = 8M - 0x400
}

#define ADD_DATA(name, obj) \
    .name : ALIGN(16) { \
        _##name##SegmentRomStart = .; \
        KEEP(obj(.data)); \
        . = ALIGN(16); \
        _##name##SegmentRomEnd = .; \
    } >rom

SECTIONS
{
    .boot : {
        KEEP(*rom_header.o(.header));
        KEEP(*boot6102.o(.data));
        . = 0x1000;
    } >rom

    .code : SUBALIGN(16) {
        _codeSegmentStart = .;
        KEEP(*entry.o(.start));
        *(.text .text.*)
        EXCLUDE_FILE(*DOOM64.WAD.o *DOOM64.WMD.o *DOOM64.WSD.o *DOOM64.WDD.o *boot6102.o) *(.data .data.*)
        *(.rodata .rodata.*)
        *(.sdata .sdata.*)
        . = ALIGN(16);
        _codeSegmentDataEnd = .;
    } >ram AT>rom
    _codeSegmentRomStart = LOADADDR(.code);
    _codeSegmentRomEnd = LOADADDR(.code) + SIZEOF(.code);

    .bss (NOLOAD) : ALIGN(16) {
        _bss_start = .;
        EXCLUDE_FILE(*audio_heap.o *cfb.o) *(.bss .bss.* .sbss .sbss.* .scommon COMMON)
        . = ALIGN(16);
        _bss_end = .;
    } >ram
    _bss_size = _bss_end - _bss_start;
    _codeSegmentEnd = _bss_end;

    .audio_heap (NOLOAD) : ALIGN(16) { *audio_heap.o(.bss .bss.* COMMON) } >ram
    .cfb (NOLOAD) : ALIGN(64) { *cfb.o(.bss .bss.* COMMON) } >ram
    /* zone heap: from here to the end of RDRAM (sized at run time from osMemSize) */
    _heapStart = ALIGN(16);
    ASSERT(_heapStart <= 0x80200000, "code+framebuffers leave too little heap below 4 MB")

    /* Game data sits at a fixed ROM address so the engine binary does not depend on the WAD
       (the patcher appends the user's data after the engine): sound data first (fixed sizes),
       the WAD last (its size varies with the added episodes). */
    ASSERT(LOADADDR(.code) + SIZEOF(.code) <= 0x200000, "engine code exceeds the 2 MB reserved before game data")
    .doom64_wmd 0x200000 : {
        _doom64_wmdSegmentRomStart = .;
        KEEP(*DOOM64.WMD.o(.data));
        . = ALIGN(16);
        _doom64_wmdSegmentRomEnd = .;
    } >rom
    ADD_DATA(doom64_wsd, *DOOM64.WSD.o)
    ADD_DATA(doom64_wdd, *DOOM64.WDD.o)
    ADD_DATA(doom64_wad, *DOOM64.WAD.o)

    /DISCARD/ : {
        *(.MIPS.abiflags) *(.reginfo) *(.pdr) *(.comment) *(.gnu.attributes) *(.mdebug*) *(.eh_frame*)
    }
}
