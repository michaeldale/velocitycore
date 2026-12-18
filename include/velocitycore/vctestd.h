#ifndef VELOCITYCORE_VCTESTD_H
#define VELOCITYCORE_VCTESTD_H

#include "velocitycore/types.h"

/* Between VCTEST.EXE and VCTESTD.VXD, the test driver that is a client. */
#define VCTESTD_START 1
#define VCTESTD_PAT 3    /* in: 1 changes core 0's unused PAT entry 7, 0 puts it back */
#define VCTESTD_READ_PAT 4 /* out: the PAT of core 0, then of a worker */
#define VCTESTD_RESULT 2 /* out: vctestd_result */
#define VCTESTD_WC 5     /* out: vctestd_wc. Write-combined memory on a worker */

/* Cycles to write 64 KB, with the type each processor had for it. */
struct vctestd_wc {
    vc_u32 error;          /* 0, or the step that could not be done */
    vc_u32 pat[2];         /* core 0's at the start: low, high */
    vc_u32 core0_wb;       /* as allocated */
    vc_u32 core0_uc;       /* PTE selects entry 7, still UC */
    vc_u32 core0_wc;       /* entry 7 set to WC on core 0 */
    vc_u32 worker_before;  /* registered, before vcMemoryTypesChanged */
    vc_u32 worker_pat_before;  /* its PAT's high dword then */
    vc_u32 worker_after;   /* after it */
    vc_u32 worker_pat_after;
    vc_u32 worker_wb;      /* the same pages registered as WB */
    vc_u32 seen_on_core0;  /* words the worker wrote that core 0 read back */
    vc_u32 page_entry;     /* Windows' entry for the first page, typed */
    vc_u32 reserved[3];
};

struct vctestd_result {
    vc_u32 finished;
    vc_u32 step;       /* how far it got */
    vc_u32 error;
    vc_u32 jobs;
    vc_u32 callbacks;
    vc_u32 wrong;      /* results that differ from core 0's */
    vc_u32 ring;       /* the job ran in */
    vc_u32 on_core0;   /* callbacks that ran on the right processor */
    vc_u32 buffer;
    vc_u32 physical;
    vc_u32 page_entry; /* from Windows' page table, to compare */
    vc_u32 delay_total_us;
    vc_u32 delay_longest_us;
    vc_u32 fault_result;
    vc_u32 fault_vector;
    vc_u32 stack_result;
    vc_u32 stack_vector;
    vc_u32 stack_eip;
    vc_u32 stack_address;
    vc_u32 stack_error;
    vc_u32 loop_result;
};

#endif
