/* Clean-room libultra OS subset for the Xbox/host build: the types and calls Doom 64 game code still
   references. Implemented in platform/common/x_ultra.c. Nothing here is copied from the SDK. */
#ifndef _OS_H_
#define _OS_H_

#include "ultratypes.h"

typedef s32  OSPri;
typedef s32  OSId;
typedef u64  OSTime;
typedef void *OSMesg;
typedef u32  OSEvent;

typedef struct OSMesgQueue_s {
    s32     validCount;
    s32     first;
    s32     msgCount;
    OSMesg *msg;
} OSMesgQueue;

typedef struct OSThread_s { int id; } OSThread;

typedef struct {
    u16 type;
    u8  pri;
    u8  status;
    OSMesgQueue *retQueue;
} OSIoMesgHdr;

typedef struct {
    OSIoMesgHdr hdr;
    void *dramAddr;
    u32   devAddr;
    u32   size;
} OSIoMesg;

typedef struct {
    u32 type, flags;
    u64 *ucode_boot; u32 ucode_boot_size;
    u64 *ucode; u32 ucode_size;
    u64 *ucode_data; u32 ucode_data_size;
    u64 *dram_stack; u32 dram_stack_size;
    u64 *output_buff; u64 *output_buff_size;
    u64 *data_ptr; u32 data_size;
    u64 *yield_data_ptr; u32 yield_data_size;
} OSTask_t;
typedef union { OSTask_t t; long long int force_structure_alignment; } OSTask;

typedef struct {
    u16 type;
    u8  status;
    u8  errno_;     /* errno is a libc macro on these targets */
} OSContStatus;

typedef struct {
    u16 button;
    s8  stick_x;
    s8  stick_y;
    u8  errno_;     /* errno is a libc macro on these targets */
    /* [Xbox] right stick, for dual-analog presets; zero on pads without one */
    s8  stick_x2;
    s8  stick_y2;
} OSContPad;

typedef struct {
    int status;
    OSMesgQueue *queue;
    int channel;
    u8  id[32];
    u8  label[32];
    int version, dir_size, inode_table, minode_table, dir_table, inode_start_page, banks, activebank;
} OSPfs;

typedef struct {
    u32  file_size;
    u32  game_code;
    u16  company_code;
    char ext_name[4];
    char game_name[16];
} OSPfsState;

#define OS_MESG_NOBLOCK 0
#define OS_MESG_BLOCK   1
#define OS_MESG_PRI_NORMAL 0
#define OS_MESG_PRI_HIGH   1
#define OS_READ  0
#define OS_WRITE 1

#define OS_PRIORITY_IDLE  0
#define OS_PRIORITY_VIMGR 254
#define OS_PRIORITY_PIMGR 150

#define OS_TV_PAL  0
#define OS_TV_NTSC 1
#define OS_TV_MPAL 2

#define MAXCONTROLLERS 4

#define CONT_A      0x8000
#define CONT_B      0x4000
#define CONT_G      0x2000
#define CONT_START  0x1000
#define CONT_UP     0x0800
#define CONT_DOWN   0x0400
#define CONT_LEFT   0x0200
#define CONT_RIGHT  0x0100
#define CONT_L      0x0020
#define CONT_R      0x0010
#define CONT_E      0x0008
#define CONT_D      0x0004
#define CONT_C      0x0002
#define CONT_F      0x0001

#define PFS_READ  0
#define PFS_WRITE 1
#define PFS_ERR_NOPACK       1
#define PFS_ERR_NEW_PACK     2
#define PFS_ERR_INCONSISTENT 3
#define PFS_ERR_CONTRFAIL    4
#define PFS_ERR_INVALID      5
#define PFS_ERR_BAD_DATA     6
#define PFS_DATA_FULL        7
#define PFS_DIR_FULL         8
#define PFS_ERR_EXIST        9
#define PFS_ERR_ID_FATAL     10
#define PFS_ERR_DEVICE       11

#define OS_K0_TO_PHYSICAL(x) ((u32)(x))
#define OS_PHYSICAL_TO_K0(x) ((void *)(x))

/* R4300 FPU control: c_convert.c/p_misc.c select round-to-minus-infinity before (int) casts. A C cast
   truncates on x86, as it does in the modern-GCC N64 build, so these are no-ops. */
#define FPCSR_RM_RM 0x00000003

/* microcode symbols the game stores into its task struct (unused here) */
extern long long int gspF3DEX_NoN_fifoTextStart[], gspF3DEX_NoN_fifoDataStart[];
extern long long int gspL3DEX_fifoTextStart[], gspL3DEX_fifoDataStart[];
extern long long int rspbootTextStart[], rspbootTextEnd[];

extern u32 osMemSize;
extern s32 osTvType;

void osCreateMesgQueue(OSMesgQueue *mq, OSMesg *msg, s32 count);
s32  osSendMesg(OSMesgQueue *mq, OSMesg msg, s32 flag);
s32  osJamMesg(OSMesgQueue *mq, OSMesg msg, s32 flag);
s32  osRecvMesg(OSMesgQueue *mq, OSMesg *msg, s32 flag);
s32  osPiStartDma(OSIoMesg *mb, s32 pri, s32 direction, u32 devAddr, void *vAddr, u32 nbytes, OSMesgQueue *mq);
void osInvalDCache(void *vaddr, s32 nbytes);
void osWritebackDCache(void *vaddr, s32 nbytes);
void osWritebackDCacheAll(void);
void *osViGetNextFramebuffer(void);
void *osViGetCurrentFramebuffer(void);
void osYieldThread(void);
u32  __osGetFpcCsr(void);
u32  __osSetFpcCsr(u32 v);
OSTime osGetTime(void);
u32  osGetCount(void);

/* cartridge EEPROM (i_settings.c), emulated as a file in x_pak.c */
#define EEPROM_TYPE_4K  0x01
#define EEPROM_TYPE_16K 0x02
s32  osEepromProbe(OSMesgQueue *mq);
s32  osEepromLongRead(OSMesgQueue *mq, u8 address, u8 *buffer, int nbytes);
s32  osEepromWrite(OSMesgQueue *mq, u8 address, u8 *buffer);

#endif
