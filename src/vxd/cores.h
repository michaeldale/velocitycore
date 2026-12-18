#ifndef VELCORE_CORES_H
#define VELCORE_CORES_H

#include "velocitycore/panel.h"
#include "velocitycore/phase1.h"
#include "velocitycore/rules.h"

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
    vc_u32 gdt[64][2];     /* 000h */
    vc_u32 unused[2];      /* 200h */
    vc_u32 back16_offset;  /* 208h */
    vc_u16 back16_selector;
    vc_u16 pad;
    vc_u32 settings;       /* 210h */
    volatile vc_u32 work;  /* 214h, raised when a job is added */
    volatile vc_u32 generation; /* 218h, of the settings below */
    vc_u32 unused2;
    struct {
        vc_u32 number;
        vc_u32 low;
        vc_u32 high;
        vc_u32 zero;
    } setting[MAX_SETTINGS]; /* 220h */
};

struct velcore_tss { /* Intel SDM vol. 3, "Task-State Segment" */
    vc_u32 link;
    vc_u32 esp0;
    vc_u32 ss0;
    vc_u32 unused1[4];
    vc_u32 cr3;
    vc_u32 eip;
    vc_u32 eflags;
    vc_u32 eax, ecx, edx, ebx, esp, ebp, esi, edi;
    vc_u32 es, cs, ss, ds, fs, gs, ldt;
    vc_u32 io_map;
};

/*
 * Each worker's own four pages: this structure, a page that is not mapped, and
 * two pages of ring 0 stack. Aligned to 16 KB, so that the worker finds the
 * structure from its stack pointer.
 */
#define WORKER_PAGES 4
#define WORKER_GUARD 1 /* the page that is not mapped */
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
    vc_u32 tr;                 /* 3Ch */
    vc_u32 base_cr3;
    volatile vc_u32 features;  /* VC_NEED_* */
    vc_u32 spin;               /* cycles it looks for work before sleeping */
    volatile vc_u32 in_job;
    volatile vc_u32 abort;     /* a VC_ result: end the job with it */
    volatile vc_u32 result;
    vc_u32 slot;
    vc_u32 job_fn;
    vc_u32 job_arg;
    vc_u32 job_cr3;
    vc_u32 job_ring0;
    vc_u32 job_stack;
    vc_u32 job_return;
    vc_u32 job_x87;
    vc_u32 job_mxcsr;
    volatile vc_u32 seen_work;
    volatile vc_u32 request;   /* 80h, this cache line is what MONITOR watches */
    volatile vc_u32 bell;
    vc_u32 pad1[14];
    void(__cdecl *begin)(struct velcore_worker *w);              /* C0h */
    vc_u32(__cdecl *next)(struct velcore_worker *w);
    void(__cdecl *finish)(struct velcore_worker *w);
    vc_u32(__cdecl *waiting)(struct velcore_worker *w, vc_u32 waiting);
    /* not used by worker32.asm */
    vc_u32 index;
    struct velcore_job *volatile job;
    volatile vc_u32 jobs;
    volatile vc_u32 faults;
    volatile vc_u32 busy[2];
    vc_u32 began[2];
    volatile vc_u32 nmis_sent;  /* F0h */
    volatile vc_u32 nmis_seen;
    volatile vc_u32 settings_seen; /* F8h */
    vc_u32 pad2;
    struct velcore_tss tss;    /* 100h */
    vc_u32 pad3[6];
    struct velcore_tss tss2;   /* 180h, for double faults */
    vc_u32 pad4[6];
    vc_u32 idt[64][2];         /* 200h */
};
#pragma pack(pop)

/* A wrong size here fails to compile. */
typedef char velcore_check_shared[sizeof(struct velcore_shared) == 0x220 + 16 * MAX_SETTINGS ? 1 : -1];
typedef char velcore_check_worker[sizeof(struct velcore_worker) == 0x400 ? 1 : -1];

#define COMMAND_PING 1ul
#define COMMAND_STOP 2ul

#define WORKER_STACK_PAGES 8 /* ring 3 stack, with a page not mapped below it */
#define CODE_HEADER_SERVICE 3
#define CODE_HEADER_DOUBLE_FAULT 4
#define CODE_HEADER_USER_RETURN 5

/* ---- velcore.asm: the Windows services the C code needs. All are cdecl. ---- */

extern vc_u32 __cdecl velcore_allocate(vc_u32 pages, vc_u32 last_page,
                                       vc_u32 *physical, vc_u32 *handle);
/* Pages that are fixed, but apart from each other in physical memory. */
extern vc_u32 __cdecl velcore_allocate_apart(vc_u32 pages, vc_u32 *handle);
extern void __cdecl velcore_free(vc_u32 handle);
extern void __cdecl velcore_let_programs_use(vc_u32 first_page, vc_u32 pages);
extern void *__cdecl velcore_map_physical(vc_u32 address, vc_u32 bytes);
extern vc_u32 __cdecl velcore_milliseconds(void);
void velcore_read_memory_types(struct vc_memory_types *types);
extern vc_u32 __cdecl velcore_lock_pages(vc_u32 first_page, vc_u32 pages);
extern void __cdecl velcore_unlock_pages(vc_u32 first_page, vc_u32 pages);
extern vc_u32 __cdecl velcore_page_entries(vc_u32 first_page, vc_u32 pages, vc_u32 *out);
extern void __cdecl velcore_mark_changed(vc_u32 page); /* one that is locked */
extern void __cdecl velcore_enter(void); /* one thread at a time from here */
extern void __cdecl velcore_leave(void);
/* Calls velcore_jobs_tick as an event after this long. 0: it could not. */
extern vc_u32 __cdecl velcore_tick_after(vc_u32 ms);
extern void __cdecl velcore_tick_cancel(vc_u32 handle);
extern vc_u32 __cdecl velcore_version(void);
/* Is a VxD with this name loaded? Eight letters, filled up with spaces. */
extern vc_u32 __cdecl velcore_driver_loaded(const char *name);
/* From now on velcore_jobs_power is told when the machine sleeps and wakes. */
extern void __cdecl velcore_watch_power(void);
/* A doubleword from the settings key, or 0. */
extern vc_u32 __cdecl velcore_setting(const char *name);
extern volatile vc_u32 velcore_device_stopped; /* by Device Manager */
extern vc_u32 velcore_image[4]; /* start, end of the driver's code, then data */

/* ---- space.c: page tables for the workers ---- */

#define SPACE_WRITE 2ul
#define SPACE_USER 4ul
#define SPACE_CACHE_BITS 0x98ul /* PWT, PCD, PAT */
struct velcore_space {
    vc_u32 *directory;
    vc_u32 physical;
    vc_u32 handle;
};
int velcore_space_create(struct velcore_space *space);
void velcore_space_destroy(struct velcore_space *space);
int velcore_space_map(struct velcore_space *space, vc_u32 linear, vc_u32 physical,
                      vc_u32 bits);
void velcore_space_unmap(struct velcore_space *space, vc_u32 linear);
/* Maps driver memory, or other memory that is present, to the same address. */
int velcore_space_mirror(struct velcore_space *space, vc_u32 linear, vc_u32 pages,
                         vc_u32 bits);

/* ---- cores.c ---- */

extern struct velcore_space velcore_base; /* what an idle worker uses */
vc_u32 velcore_cores_running(void);
vc_u32 velcore_cores_count(void); /* with those that did not answer */
struct velcore_worker *velcore_cores_worker(vc_u32 index);
vc_u32 velcore_cores_kind(vc_u32 index);
vc_u32 velcore_cores_reason(void);
vc_u32 velcore_cores_mwait(void);
/* For vcWaitFor: core 0 sleeps in MWAIT until a program's word holds a value. */
int velcore_cores_can_wait(void);
vc_u32 velcore_cores_wait_for(vc_u32 address, vc_u32 value, vc_u32 us);
void velcore_cores_status(struct vc_status *status);
void velcore_cores_read_settings(void); /* used at the next start */
vc_u32 velcore_cores_cycles_per_us(void);
vc_u32 velcore_cores_boot_features(void);
vc_u32 velcore_cores_start_default(void); /* VELCORE_* result */
void velcore_cores_nudge(vc_u32 index);   /* an NMI */
void velcore_cores_job_added(void);       /* with the lock held */
void velcore_cores_new_settings(void);   /* reads core 0's MTRRs and PAT again */
int velcore_cores_have_settings(void);   /* every worker has them */
void velcore_cores_wake_all(void);       /* with the lock held */
int velcore_cores_passed(vc_u32 from, vc_u32 us);
int velcore_cores_other_driver(void);
void velcore_cores_abandon(void);        /* another driver has them */
void velcore_cores_halt(vc_u32 index);    /* INIT: at once, whatever it does */
int velcore_cores_restart(vc_u32 index);  /* INIT, for one that does not react */
/* Puts what every client's space needs for the present workers into it. */
int velcore_cores_attach(struct velcore_space *space);
void velcore_cores_detach(struct velcore_space *space);

extern vc_u32 velcore_cycles(void);
#pragma aux velcore_cycles = ".586" "rdtsc" value [eax] modify [edx];
extern void velcore_relax(void);
#pragma aux velcore_relax = 0xF3 0x90;
extern vc_u32 velcore_interrupts_off(void);
#pragma aux velcore_interrupts_off = "pushfd" "pop eax" "cli" value [eax];
extern void velcore_interrupts_back(vc_u32 flags);
#pragma aux velcore_interrupts_back = "push eax" "popfd" parm [eax];

vc_u32 __cdecl velcore_cores_control(vc_u32 code, const vc_u32 *in, vc_u32 in_bytes,
                                     vc_u32 *out, vc_u32 out_bytes, vc_u32 *returned);
void __cdecl velcore_cores_stop(void);

/* ---- jobs.c ---- */

void __cdecl velcore_worker_begin(struct velcore_worker *w);
vc_u32 __cdecl velcore_worker_next(struct velcore_worker *w);
void __cdecl velcore_worker_finish(struct velcore_worker *w);
vc_u32 __cdecl velcore_worker_waiting(struct velcore_worker *w, vc_u32 waiting);
void velcore_jobs_started(void);  /* there are workers again */
void velcore_jobs_stopping(void); /* ends every job with VC_LOST */
int velcore_jobs_taken(void);     /* 1: another driver took the cores; all is ended */
void __cdecl velcore_jobs_tick(void);
void __cdecl velcore_jobs_unload(void);
void __cdecl velcore_jobs_power(vc_u32 wake);
void __cdecl velcore_jobs_close_handle(vc_u32 handle, vc_u32 process);
vc_u32 __cdecl velcore_jobs_control(vc_u32 code, const vc_u32 *in, vc_u32 in_bytes,
                                    vc_u32 *out, vc_u32 out_bytes, vc_u32 *returned,
                                    vc_u32 handle, vc_u32 process);
extern const struct vc_driver_table velcore_table;

#endif
