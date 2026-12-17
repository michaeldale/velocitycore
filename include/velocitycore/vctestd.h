#ifndef VELOCITYCORE_VCTESTD_H
#define VELOCITYCORE_VCTESTD_H

#include "velocitycore/types.h"

/* Between VCTEST.EXE and VCTESTD.VXD, the test driver that is a client. */
#define VCTESTD_START 1
#define VCTESTD_PAT 3    /* in: 1 changes core 0's unused PAT entry 7, 0 puts it back */
#define VCTESTD_READ_PAT 4 /* out: the PAT of core 0, then of a worker */
#define VCTESTD_RESULT 2 /* out: vctestd_result */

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
