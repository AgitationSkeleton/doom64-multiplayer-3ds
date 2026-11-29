# RSP microcode blobs (extracted from the N64 SDK objects by Makefile.gcc into $(BUILD)/ucode).
# Symbol names match what the game code and libultra expect.

.macro UCODE_TEXT name, file
    .section .text
    .balign 16
    .global \name\()TextStart
    .global \name\()TextEnd
\name\()TextStart:
    .incbin "\file"
\name\()TextEnd:
.endm

.macro UCODE_DATA name, file
    .section .data
    .balign 16
    .global \name\()DataStart
    .global \name\()DataEnd
\name\()DataStart:
    .incbin "\file"
\name\()DataEnd:
.endm

UCODE_TEXT rspboot,             UCODE_DIR/rspboot.text
UCODE_TEXT gspF3DEX_NoN_fifo,   UCODE_DIR/f3dex.text
UCODE_TEXT gspL3DEX_fifo,       UCODE_DIR/l3dex.text
UCODE_TEXT aspMain,             UCODE_DIR/aspmain.text

UCODE_DATA gspF3DEX_NoN_fifo,   UCODE_DIR/f3dex.data
UCODE_DATA gspL3DEX_fifo,       UCODE_DIR/l3dex.data
UCODE_DATA aspMain,             UCODE_DIR/aspmain.data
