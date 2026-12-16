#ifndef VELCORE_CORES_H
#define VELCORE_CORES_H

#include "velocitycore/phase1.h"

/* Memory shared with the code in src\worker. Keep both in step. */

/* The parameters in the page below 1 MB, at 100h. start16.asm */
#define START_PARAMETERS 0x100
#define START_BACK16 0xC0
#pragma pack(push, 1)
struct velcore_start {
    volatile vc_u32 owner;
    volatile vc_u32 stage;
    volatile vc_u32 mode; /* 0 start, 1 go straight to the ROM and park */
    volatile vc_u32 parked;
    vc_u16 gdt_limit;
    vc_u32 gdt_base;
    vc_u16 pad1;
    vc_u16 idt_limit;
    vc_u32 idt_base;
    vc_u16 pad2;
    vc_u32 cr3;
    vc_u32 cr0;
    vc_u32 entry;
    vc_u16 entry_selector;
    vc_u16 pad3;
    vc_u32 worker;
    vc_u16 rom_offset;
    vc_u16 rom_segment;
    vc_u16 real_idt_limit;
    vc_u32 real_idt_base;
    vc_u16 pad4;
    vc_u16 real_offset;
    vc_u16 real_segment;
};

/* One page for all workers. */
#define MAX_SETTINGS 40
struct velcore_shared {
    vc_u32 gdt[32][2];     /* 000h */
    vc_u32 idt[32][2];     /* 100h */
    vc_u32 unused[2];      /* 200h */
    vc_u32 back16_offset;  /* 208h */
    vc_u16 back16_selector;
    vc_u16 pad;
    vc_u32 settings;       /* 210h */
    vc_u32 unused2[3];
    struct {
        vc_u32 number;
        vc_u32 low;
        vc_u32 high;
        vc_u32 zero;
    } setting[MAX_SETTINGS]; /* 220h */
};

/* The first bytes of each worker's own 8 KB. The rest is its stack. */
struct velcore_worker {
    volatile vc_u32 state;     /* VELCORE_WORKER_* */
    volatile vc_u32 done;      /* equals request when there is no work */
    volatile vc_u32 command;
    volatile vc_u32 apic_id;
    vc_u32 use_mwait;
    volatile vc_u32 wakes;
    volatile vc_u32 vector;
    volatile vc_u32 error;
    volatile vc_u32 eip;
    volatile vc_u32 cr2;
    volatile vc_u32 different;
    vc_u32 shared;
    vc_u32 start;              /* the page below 1 MB, mapped to its own address */
    volatile vc_u32 asleep;
    volatile vc_u32 remaining;
    vc_u32 pad[17];
    volatile vc_u32 request;   /* 80h, alone in its cache line */
};
#pragma pack(pop)

#define COMMAND_PING 1ul
#define COMMAND_STOP 2ul

/* In velcore.asm: the Windows services the C code needs. All are cdecl. */
extern vc_u32 __cdecl velcore_allocate(vc_u32 pages, vc_u32 last_page,
                                       vc_u32 *physical, vc_u32 *handle);
extern void __cdecl velcore_free(vc_u32 handle);
extern void *__cdecl velcore_map_physical(vc_u32 address, vc_u32 bytes);
extern vc_u32 __cdecl velcore_milliseconds(void);

/* Called from velcore.asm. */
vc_u32 __cdecl velcore_cores_control(vc_u32 code, const vc_u32 *in, vc_u32 in_bytes,
                                     vc_u32 *out, vc_u32 out_bytes, vc_u32 *returned);
void __cdecl velcore_cores_stop(void);

#endif
