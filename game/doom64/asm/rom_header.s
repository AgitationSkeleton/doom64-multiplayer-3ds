# N64 ROM header (0x40 bytes). Checksums are filled in by tools/romtools/n64crc.py.
.section .header, "a"
.byte  0x80, 0x37, 0x12, 0x40      # PI BSD domain 1
.word  0x0000000F                  # clock rate
.word  __start                     # entry point
.word  0x0000144C                  # libultra revision
.word  0x00000000                  # CRC1
.word  0x00000000                  # CRC2
.word  0x00000000
.word  0x00000000
.ascii "DOOM64 SPLITSCREEN  "      # 20-char internal name
.byte  0x00, 0x00, 0x00, 0x00
.byte  0x00, 0x00, 0x00
.ascii "N"                         # media: cartridge
.ascii "ED"                        # EverDrive homebrew header: save type in the next-but-one byte
.ascii "E"                         # region: USA
.byte  0x10                        # EverDrive: save type EEPROM 4K (settings), no RTC
