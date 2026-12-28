/*
 * The numbers of interface version 1. velcore.lib is inside programs that will
 * not be rebuilt, so when a check here fails, the change is wrong, not the
 * check. New fields go at the end, and get checks of their own.
 * Version 1 is frozen as 0.1.0 had it
 * (docs/decisions/2026-12-29-interface-version-1-frozen.md).
 */
#include <stddef.h>
#include <stdio.h>

#include "velocitycore/driver.h"
#include "velocitycore/phase1.h"

/* The calls, written out again: this does not compile if one has changed. */
VC_CLIENT *__cdecl vcOpen(vc_u32);
VC_CLIENT *__cdecl vcOpenEx(vc_u32, vc_u32);
void __cdecl vcClose(VC_CLIENT *);
int __cdecl vcGetInfo(VC_CLIENT *, VC_INFO *);
const char *__cdecl vcReason(vc_u32);
int __cdecl vcHas(VC_CLIENT *, vc_u32);
void *__cdecl vcAlloc(VC_CLIENT *, vc_u32);
void *__cdecl vcAllocEx(VC_CLIENT *, vc_u32, vc_u32, vc_u32 *);
int __cdecl vcFree(VC_CLIENT *, void *);
int __cdecl vcRegister(VC_CLIENT *, void *, vc_u32);
int __cdecl vcUnregister(VC_CLIENT *, void *);
int __cdecl vcMemoryTypesChanged(VC_CLIENT *);
vc_u32 __cdecl vcSubmit(VC_CLIENT *, VC_JOB *);
vc_u32 __cdecl vcWait(VC_CLIENT *, VC_JOB *, vc_u32);
vc_u32 __cdecl vcCancel(VC_CLIENT *, VC_JOB *);
vc_u32 __cdecl vcParallelFor(VC_CLIENT *, void(__cdecl *)(void *, vc_u32), void *, vc_u32,
                             vc_u32, void(__cdecl *)(void *, vc_u32));
VC_THREAD *__cdecl vcThreadStart(VC_CLIENT *, void(__cdecl *)(VC_THREAD *, void *), void *,
                                 vc_u32);
void __cdecl vcThreadSignal(VC_THREAD *);
void __cdecl vcThreadSpin(VC_THREAD *, vc_u32);
vc_u32 __cdecl vcThreadStop(VC_THREAD *, vc_u32);
vc_u32 __cdecl vcThreadResult(VC_THREAD *);
int __cdecl vcThreadOnWorker(const VC_THREAD *);
int __cdecl vcThreadWait(VC_THREAD *);
void __cdecl vcLock(volatile vc_u32 *);
void __cdecl vcUnlock(volatile vc_u32 *);
vc_u32 __cdecl vcAdd(volatile vc_u32 *, vc_u32);
void __cdecl vcRelax(void);
int __cdecl vcWaitFor(VC_CLIENT *, const volatile vc_u32 *, vc_u32, vc_u32);

static int failures;
static int checks;

static void is(unsigned long value, unsigned long number, int line, const char *text)
{
    checks++;
    if (value != number) {
        failures++;
        printf("FAIL line %d: %s is %lu, version 1 has %lu\n", line, text, value, number);
    }
}

#define IS(value, number) is((unsigned long)(value), number, __LINE__, #value)
#define AT(type, field, number) IS(offsetof(type, field), number)

int main(void)
{
    IS(VC_API_VERSION, 0x00010000ul);
    IS(VC_DIOC_OPEN, 32);
    IS(VC_DIOC_INFO, 33);
    IS(VC_DIOC_ALLOC, 34);
    IS(VC_DIOC_FREE, 35);
    IS(VC_DIOC_REGISTER, 36);
    IS(VC_DIOC_UNREGISTER, 37);
    IS(VC_DIOC_SUBMIT, 38);
    IS(VC_DIOC_WAKE, 39);
    IS(VC_DIOC_CANCEL, 40);
    IS(VC_DIOC_MEMORY_TYPES, 41);
    IS(VC_DIOC_WAIT_FOR, 42);
    IS(VC_WORKER_INTERRUPT, 0x3E);
    IS(VC_CALL_FINISHED, 0);
    IS(VC_CALL_WAIT, 1);

    IS(VC_PENDING, 0);
    IS(VC_DONE, 1);
    IS(VC_FAULT, 2);
    IS(VC_TIMEOUT, 3);
    IS(VC_LOST, 4);
    IS(VC_UNSUPPORTED, 5);
    IS(VC_CANCELLED, 6);
    IS(VC_NEED_MMX, 1);
    IS(VC_NEED_SSE, 2);
    IS(VC_NEED_SSE2, 4);
    IS(VC_NEED_AVX, 8);
    IS(VC_NEED_AVX2, 16);
    IS(VC_ALLOC_CONTIGUOUS, 1);
    IS(VC_SUBMIT_THREAD, 1);
    IS(VC_FEATURE_MEMORY_TYPES, 1);
    IS(VC_FEATURE_WAIT_FOR, 2);
    IS(VC_OPEN_NO_MODULE, 1);
    IS(VC_SPIN_DEFAULT, 0xFFFFFFFFul);
    IS(VC_SLOT_FREE, 0);
    IS(VC_SLOT_CLAIMED, 1);
    IS(VC_SLOT_WAITING, 2);
    IS(VC_SLOT_RUNNING, 3);
    IS(VC_SLOT_FINISHED, 4);

    IS(VC_ANY_SLOT, 0xFFFFFFFFul);
    IS(VC_WORKER_CORE, 0);
    IS(VC_WORKER_THREAD, 1);
    IS(VC_WORKER_BOOT_THREAD, 2);
    IS(VC_INFO_WORKERS, 16);

    /* VC_INFO.reason. Programs may compare it, or have the texts of their library. */
    IS(VELCORE_OK, 0);
    IS(VELCORE_NO_CPUID, 1);
    IS(VELCORE_ONE_CORE, 2);
    IS(VELCORE_X2APIC, 3);
    IS(VELCORE_NO_APIC, 4);
    IS(VELCORE_NO_MEMORY, 5);
    IS(VELCORE_NO_ANSWER, 6);
    IS(VELCORE_NOT_PARKED, 7);
    IS(VELCORE_BUSY, 8);
    IS(VELCORE_NOT_STARTED, 9);
    IS(VELCORE_SWITCHED_OFF, 10);
    IS(VELCORE_OTHER_DRIVER, 11);
    IS(VELCORE_SUSPENDED, 12);

    AT(VC_FAULT_PLACE, vector, 0);
    AT(VC_FAULT_PLACE, error, 4);
    AT(VC_FAULT_PLACE, eip, 8);
    AT(VC_FAULT_PLACE, address, 12);
    IS(sizeof(VC_FAULT_PLACE), 16);

    AT(VC_JOB, fn, 0);
    AT(VC_JOB, arg, 4);
    AT(VC_JOB, needs, 8);
    AT(VC_JOB, fn_plain, 12);
    AT(VC_JOB, limit_ms, 16);
    AT(VC_JOB, result, 20);
    AT(VC_JOB, worker, 24);
    AT(VC_JOB, cycles, 28);
    AT(VC_JOB, fault, 32);
    AT(VC_JOB, slot, 48);
    IS(sizeof(VC_JOB), 52); /* it has no size field, so it cannot grow either */

    AT(struct vc_slot, state, 0);
    AT(struct vc_slot, result, 4);
    AT(struct vc_slot, fault, 8);
    AT(struct vc_slot, worker, 24);
    AT(struct vc_slot, cycles, 28);
    AT(struct vc_slot, signal, 32);
    AT(struct vc_slot, stop, 36);
    AT(struct vc_slot, sleeping, 40);
    AT(struct vc_slot, pause, 44);

    AT(struct vc_open_reply, api_version, 4);
    AT(struct vc_open_reply, slots, 8);
    AT(struct vc_open_reply, slot_count, 12);
    AT(struct vc_open_reply, slot_bytes, 16);
    AT(struct vc_open_reply, scratch, 20);
    AT(struct vc_open_reply, scratch_bytes, 24);
    AT(struct vc_open_reply, mwait, 28);
    AT(struct vc_open_reply, features, 32);
    AT(struct vc_open_reply, stack_bytes, 36);
    IS(VC_OPEN_REPLY_V1, 64);
    IS(sizeof(struct vc_open_reply) >= 64, 1);

    AT(struct vc_submit, slot, 4);
    AT(struct vc_submit, flags, 8);
    AT(struct vc_submit, fn, 12);
    AT(struct vc_submit, arg, 16);
    AT(struct vc_submit, needs, 20);
    AT(struct vc_submit, limit_ms, 24);
    AT(struct vc_submit, x87_control, 28);
    AT(struct vc_submit, mxcsr, 32);
    AT(struct vc_submit, callback, 36);
    AT(struct vc_submit, reference, 40);
    IS(VC_SUBMIT_V1, 44);
    IS(sizeof(struct vc_submit) >= 44, 1);

    AT(VC_INFO, driver_version, 4);
    AT(VC_INFO, workers, 8);
    AT(VC_INFO, reason, 12);
    AT(VC_INFO, core0_features, 16);
    AT(VC_INFO, cycles_per_us, 20);
    AT(VC_INFO, driver_features, 24);
    AT(VC_INFO, worker, 32);
    AT(VC_INFO, worker[1].kind, 64);
    AT(VC_INFO, worker[0].features, 36);
    AT(VC_INFO, worker[0].jobs, 40);
    AT(VC_INFO, worker[0].faults, 44);
    AT(VC_INFO, worker[0].busy_low, 48);
    AT(VC_INFO, worker[0].busy_high, 52);
    IS(VC_INFO_V1, 544);
    IS(sizeof(VC_INFO) >= 544, 1);

    AT(struct vc_driver_table, open, 8);
    AT(struct vc_driver_table, close, 12);
    AT(struct vc_driver_table, info, 16);
    AT(struct vc_driver_table, alloc, 20);
    AT(struct vc_driver_table, free, 24);
    AT(struct vc_driver_table, register_memory, 28);
    AT(struct vc_driver_table, unregister_memory, 32);
    AT(struct vc_driver_table, submit, 36);
    AT(struct vc_driver_table, wake, 40);
    AT(struct vc_driver_table, cancel, 44);
    AT(struct vc_driver_table, memory_types, 48);
    IS(VC_DRIVER_TABLE_V1, 52);
    IS(sizeof(struct vc_driver_table) >= 52, 1);
    printf("interface: %d checks, %d failed\n", checks, failures);
    return failures != 0;
}
