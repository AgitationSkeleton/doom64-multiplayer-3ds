/*
 * x_pak.c - Controller Pak emulation for the I_*PakFile calls (password/config saves).
 *
 * One emulated pak (player 1's, as on N64) is kept as a small image file written through plat_save_file
 * ("pak0.bin": the target maps it to its save folder, E:\UDATA\<title id>\... on Xbox). Layout: a header and
 * 16 directory entries mirroring OSPfsState, then 16 data slots of up to 512 bytes. The pak "has" 123 pages
 * of 256 bytes, like a real one, so the game's free-space checks behave the same.
 */
#include <string.h>
#include <stdlib.h>
#include "doomdef.h"
#include "plat.h"
#include "x_platform.h"

#define PAK_MAGIC   0x44363450u   /* "P46D" */
#define PAK_FILES   16
#define SLOT_BYTES  512
#define PAK_PAGES   123

typedef struct {
    u32 magic;
    u32 version;
    u32 used[PAK_FILES];
    u32 file_size[PAK_FILES];
    u32 game_code[PAK_FILES];
    u16 company_code[PAK_FILES];
    char ext_name[PAK_FILES][4];
    char game_name[PAK_FILES][16];
    u8  data[PAK_FILES][SLOT_BYTES];
} PakImage;

static PakImage pak;
static int pak_loaded;
static int pak_ram;     /* [3DS] net game: an empty pak that is never written, identical on every console */

void x_pak_ram_only(void)
{
    pak_ram = 1;
    pak_loaded = 1;
    memset(&pak, 0, sizeof(pak));
    pak.magic = PAK_MAGIC;
    pak.version = 1;
}

extern s32 ControllerPakStatus;
extern s32 FilesUsed;

#define COMPANY_CODE 0x3544
#define GAME_CODE    0x4e444d45

static void pak_load(void)
{
    int size;
    void *p;
    if (pak_loaded) return;
    pak_loaded = 1;
    memset(&pak, 0, sizeof(pak));
    pak.magic = PAK_MAGIC;
    pak.version = 1;
    p = plat_load_file("save:pak0.bin", &size);
    if (p) {
        if (size == (int)sizeof(PakImage) && ((PakImage *)p)->magic == PAK_MAGIC)
            memcpy(&pak, p, sizeof(pak));
        else
            plat_log("pak0.bin: wrong size or magic, starting empty");
        free(p);
    }
}

static int pak_save(void)
{
    if (pak_ram) return 0;
    return plat_save_file("save:pak0.bin", &pak, sizeof(pak)) ? 0 : PFS_ERR_DEVICE;
}

static void refresh_state(void)
{
    int i;
    Pak_Memory = PAK_PAGES;
    FilesUsed = 0;
    for (i = 0; i < PAK_FILES; i++) {
        OSPfsState *s = &FileState[i];
        memset(s, 0, sizeof(*s));
        if (pak.used[i]) {
            s->file_size = pak.file_size[i];
            s->game_code = pak.game_code[i];
            s->company_code = pak.company_code[i];
            memcpy(s->ext_name, pak.ext_name[i], 4);
            memcpy(s->game_name, pak.game_name[i], 16);
            Pak_Memory -= (s->file_size >> 8);
            FilesUsed++;
        }
    }
}

void x_pak_init(void)
{
    int i;
    for (i = 67; i < 256; i++) Pak_Table[i] = ' ';
    pak_load();
    refresh_state();
}

int I_CheckControllerPak(void)
{
    pak_load();
    refresh_state();
    ControllerPakStatus = 1;
    return 0;
}

int I_DeletePakFile(int filenumb)
{
    int ret = 0;
    if (filenumb < 0 || filenumb >= PAK_FILES) return PFS_ERR_INVALID;
    if (pak.used[filenumb]) {
        pak.used[filenumb] = 0;
        pak.file_size[filenumb] = 0;
        memset(pak.data[filenumb], 0, SLOT_BYTES);
        ret = pak_save();
    }
    refresh_state();
    return ret;
}

int I_SavePakFile(int filenumb, int flag, byte *data, int size)
{
    if (filenumb < 0 || filenumb >= PAK_FILES || !pak.used[filenumb]) return PFS_ERR_INVALID;
    if (size > SLOT_BYTES) size = SLOT_BYTES;
    if (flag == PFS_WRITE) {
        memcpy(pak.data[filenumb], data, size);
        return pak_save();
    }
    memcpy(data, pak.data[filenumb], size);
    return 0;
}

int I_ReadPakFile(void)
{
    int i;
    Pak_Data = NULL;
    Pak_Size = 0;
    for (i = 0; i < PAK_FILES; i++) {
        if (pak.used[i] && pak.company_code[i] == COMPANY_CODE && pak.game_code[i] == GAME_CODE &&
            memcmp(pak.game_name[i], Game_Name, 16) == 0) {
            File_Num = i;
            Pak_Size = pak.file_size[i];
            Pak_Data = (byte *)Z_Malloc(Pak_Size, PU_STATIC, NULL);
            memcpy(Pak_Data, pak.data[i], Pak_Size);
            return 0;
        }
    }
    return PFS_ERR_INVALID;
}

int I_CreatePakFile(void)
{
    int i;
    Pak_Size = (Pak_Memory < 2) ? 256 : 512;
    Pak_Data = (byte *)Z_Malloc(Pak_Size, PU_STATIC, NULL);
    D_memset(Pak_Data, 0, Pak_Size);
    for (i = 0; i < PAK_FILES; i++) {
        if (!pak.used[i]) {
            pak.used[i] = 1;
            pak.file_size[i] = Pak_Size;
            pak.game_code[i] = GAME_CODE;
            pak.company_code[i] = COMPANY_CODE;
            memset(pak.ext_name[i], 0, 4);
            memcpy(pak.game_name[i], Game_Name, 16);
            memset(pak.data[i], 0, SLOT_BYTES);
            File_Num = i;
            refresh_state();
            return pak_save();
        }
    }
    return PFS_DIR_FULL;
}

/* ------------------------------------------------------------------ cartridge EEPROM (i_settings.c)
 *
 * The N64 build keeps its options (multiplayer setup, key bindings and preset, sensitivity, volumes, display,
 * autorun, per-player options) in a 4K cartridge EEPROM through i_settings.c. Here the EEPROM is an image file,
 * "save:eeprom.bin" (sdmc:/3ds/doom64mp/saves/), beside pak0.bin. i_settings.c lays its settings_t over the image
 * in the CPU's own byte order, so the file is not interchangeable with an N64 cartridge save (it never needs to be).
 * Writes change the image in memory; x_eeprom_flush() (end of each frame) writes the file once if anything
 * changed, so a settings save that touches many 8-byte blocks is a single SD write.
 *
 * The emulated chip is a 16K EEPROM (2048 bytes, 256 blocks), which i_settings.c accepts as well as a 4K one and
 * reads only the first EEP_BYTES of. Today's settings (v8, 312 bytes) fit the 4K size, but if the N64 code moves
 * to a 16K EEPROM when settings_t outgrows 512 bytes, the port keeps working with no change. The file stays 512
 * bytes (what builds before 2026-11-28 read and wrote) while nothing past byte 512 is used; a 512-byte file
 * loads into the front of the image. Old settings layouts (v1-v7) inside the image are migrated by i_settings.c.
 *
 * [3DS] Net game (x_pak_ram_only): there is no EEPROM. Settings decide how pad words are read (bindings, preset,
 * sensitivity) and the multiplayer defaults, so every console must boot with the same ones: the defaults, as
 * with no EEPROM on N64. The host's menu choices are then never saved on the guests either.
 */
#define EEP_SIZE     2048               /* EEPROM 16K: 256 blocks of 8 bytes */
#define EEP_SIZE_4K  512                /* EEPROM 4K: the file size while the upper part is unused */

OSMesgQueue sys_msgque_joy;             /* i_main.c's SI queue; i_settings.c passes it, nothing reads it here */
static u8  eep[EEP_SIZE];
static int eep_loaded, eep_dirty;

static void eep_load(void)
{
    int size;
    void *p;
    if (eep_loaded) return;
    eep_loaded = 1;
    memset(eep, 0, sizeof(eep));
    p = plat_load_file("save:eeprom.bin", &size);
    if (p) {
        if (size == EEP_SIZE || size == EEP_SIZE_4K) memcpy(eep, p, size);
        else plat_log("eeprom.bin: wrong size %d, starting empty", size);
        free(p);
    }
}

s32 osEepromProbe(OSMesgQueue *mq)
{
    if (pak_ram) return 0;              /* net game: no EEPROM (see above) */
    eep_load();
    return EEPROM_TYPE_16K;
}

s32 osEepromLongRead(OSMesgQueue *mq, u8 address, u8 *buffer, int nbytes)
{
    int ofs = (int)address * 8;
    if (pak_ram || nbytes < 0 || ofs + nbytes > EEP_SIZE) return -1;
    eep_load();
    memcpy(buffer, eep + ofs, nbytes);
    return 0;
}

s32 osEepromWrite(OSMesgQueue *mq, u8 address, u8 *buffer)
{
    int ofs = (int)address * 8;         /* u8 block address: 256 blocks, exactly the 16K chip */
    if (pak_ram || ofs + 8 > EEP_SIZE) return -1;
    eep_load();
    if (memcmp(eep + ofs, buffer, 8) != 0) {
        memcpy(eep + ofs, buffer, 8);
        eep_dirty = 1;
    }
    return 0;
}

void x_eeprom_flush(void)
{
    int i, size = EEP_SIZE_4K;
    if (!eep_dirty || pak_ram) return;
    for (i = EEP_SIZE_4K; i < EEP_SIZE; i++)
        if (eep[i]) { size = EEP_SIZE; break; }
    eep_dirty = 0;
    if (!plat_save_file("save:eeprom.bin", eep, size))
        plat_log("eeprom.bin: save failed");
}
