/*
 * The numbers of interface version 1. velcore.lib is inside programs that will
 * not be rebuilt, so when a check here fails, the change is wrong, not the
 * check. New fields go at the end, and get checks of their own.
 * Until version 1 is frozen (see velcore.h) a change is allowed, on purpose.
 */
#include <stddef.h>
#include <stdio.h>

#include "velocitycore/driver.h"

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
    IS(VC_API_VERSION >> 16, 1);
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
