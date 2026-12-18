#ifndef VELOCITYCORE_PHASE0_H
#define VELOCITYCORE_PHASE0_H

#include "velocitycore/types.h"

/*
 * What the Phase 0 tools ask the two VxDs. This is not the programming
 * interface of VelocityCore; that comes with Phase 2.
 */

#define VELCORE_DIOC_STATE 1

/* Keep in step with velcore_state in src\vxd\velcore.asm. */
struct velcore_state {
    vc_u32 bytes;
    vc_u32 version; /* major << 16 | minor << 8 | patch */
    vc_u32 dynamic;
    vc_u32 devnodes;
    vc_u32 load_type;
    vc_u32 register_result;
    vc_u32 starts;
    vc_u32 stops;
    vc_u32 removes;
    vc_u32 shutdowns;
    vc_u32 last_function;
    vc_u32 active;
    /* From 0.1.0 builds of 19 Dec 2026 on; `bytes` is 48 without it. */
    char build[64]; /* "VelocityCore 0.1.0 <commit>", zeros after */
};
#define VELCORE_STATE_OLD_BYTES 48u

/* VCSURVEY.VXD: in {physical address}, out up to 4096 bytes from there. */
#define VCSURVEY_DIOC_READ 1
/* VCSURVEY.VXD: out, struct vcsurvey_registers. */
#define VCSURVEY_DIOC_REGISTERS 2

/* Keep in step with survey_registers in tools\diag\vcsurvey.asm. Values the
 * processor does not have are zero; `have` says which were read. */
#define VCSURVEY_HAVE_APIC 1u
#define VCSURVEY_HAVE_MTRR 2u
#define VCSURVEY_HAVE_PAT 4u
#define VCSURVEY_HAVE_APIC_REGISTERS 8u /* only while the APIC is on */
struct vcsurvey_registers {
    vc_u32 have;
    vc_u32 cr0;
    vc_u32 cr3;
    vc_u32 cr4;
    vc_u32 apic_base[2];    /* MSR 1Bh */
    vc_u32 pat[2];          /* MSR 277h */
    vc_u32 mtrr_cap[2];     /* MSR FEh */
    vc_u32 mtrr_default[2]; /* MSR 2FFh */
    vc_u32 mtrr[16][2];     /* MSR 200h to 20Fh, as many as the CPU has */
    vc_u32 apic_id;         /* APIC registers 20h, 30h, F0h, 350h, 360h */
    vc_u32 apic_version;
    vc_u32 apic_spurious;
    vc_u32 apic_lint0;
    vc_u32 apic_lint1;
};

#endif
