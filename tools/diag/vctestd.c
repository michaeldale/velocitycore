/*
 * The work of VCTESTD.VXD, see vctestd.asm. A driver as a client: ring 0 jobs,
 * a callback on core 0 for each, a contiguous buffer used again and again, and
 * three jobs that go wrong.
 */
#include "velocitycore/driver.h"
#include "velocitycore/vctestd.h"

#define ROUNDS 200
#define WORDS 1024

extern const struct vc_driver_table *__cdecl vctestd_find(void);
extern vc_u32 __cdecl vctestd_page_entry(void *address);
extern vc_u8 test_code_start;
extern vc_u8 velcore_code_end; /* src\vxd\begin.asm and end.asm */
extern vc_u8 velcore_data_start;
extern vc_u8 velcore_data_end;

extern vc_u32 cycles(void);
#pragma aux cycles = ".586" "rdtsc" value [eax] modify [edx];
extern vc_u32 code_segment(void);
#pragma aux code_segment = "xor eax, eax" "mov ax, cs" value [eax];
extern vc_u32 processor(void);
#pragma aux processor = ".586" "mov eax, 1" "cpuid" "shr ebx, 24" value [ebx] \
    modify [eax ecx edx];

static const struct vc_driver_table *table;
static struct vctestd_result result;
static vc_u32 client;
static vc_u32 opened;
static vc_u32 core0;
static vc_u32 cycles_per_us;
static vc_u32 *pool; /* ROUNDS uses of one buffer */
static struct vc_submit submit;
static volatile vc_u32 ended_at;
static volatile vc_u32 ring;

static vc_u32 fill(vc_u32 *at, vc_u32 seed)
{
    vc_u32 sum = 0;
    vc_u32 i;

    for (i = 1; i < WORDS; i++) {
        seed = seed * 69069ul + 1;
        at[i] = seed;
        sum = ((sum << 1) | (sum >> 31)) ^ seed;
    }
    return sum;
}

static void __cdecl work(void *arg)
{
    ring = code_segment() & 3;
    ((vc_u32 *)arg)[0] = fill((vc_u32 *)arg, result.callbacks);
    ended_at = cycles();
}

static void __cdecl bad_pointer(void *arg)
{
    *(volatile vc_u32 *)arg = 1;
}

/* Pushes until the stack is full. The fault then has no room for its own data,
 * which makes it a double fault. (ENTER, as a compiler uses, can fault while
 * there is still room, and then it is an ordinary page fault.) */
extern void push_for_ever(void);
#pragma aux push_for_ever = "again: push eax" "jmp short again";
static void __cdecl bad_stack(void *arg)
{
    arg = arg;
    push_for_ever();
}

static void __cdecl bad_loop(void *arg)
{
    while (*(volatile vc_u32 *)arg != 0x12345678ul) {
    }
}

static void __cdecl called_back(void *reference, const struct vc_slot *slot);

static void next(VC_FUNCTION fn, void *arg, vc_u32 limit_ms)
{
    vc_u32 answer;

    submit.bytes = sizeof submit;
    submit.slot = VC_ANY_SLOT;
    submit.fn = fn;
    submit.arg = arg;
    submit.limit_ms = limit_ms;
    submit.x87_control = 0x37F;
    submit.mxcsr = 0x1F80;
    submit.callback = called_back;
    submit.reference = &result;
    answer = table->submit(client, &submit);
    if (answer != VC_PENDING) {
        result.error = 1000 + answer;
        result.finished = 1;
    }
}

/* Each callback starts the next job, as a driver with a steady flow would. */
static void __cdecl called_back(void *reference, const struct vc_slot *slot)
{
    static vc_u32 check[WORDS];
    vc_u32 delay;

    if (reference != &result || result.finished) {
        return;
    }
    if (result.step == 3) {
        delay = (cycles() - ended_at) / cycles_per_us;
        result.on_core0 += processor() == core0;
        if (slot->result != VC_DONE || pool[0] != fill(check, result.callbacks)) {
            result.wrong++;
        }
        result.ring = ring;
        result.callbacks++;
        result.delay_total_us += delay;
        if (delay > result.delay_longest_us) {
            result.delay_longest_us = delay;
        }
        if (result.callbacks < ROUNDS) {
            next(work, pool, 0);
        } else {
            result.step = 4;
            next(bad_pointer, (void *)0xC0000000ul, 0);
        }
        return;
    }
    if (result.step == 4) {
        result.fault_result = slot->result;
        result.fault_vector = slot->fault.vector;
        result.step = 5;
        next(bad_stack, pool, 0);
        return;
    }
    if (result.step == 5) {
        result.stack_result = slot->result;
        result.stack_vector = slot->fault.vector;
        result.stack_eip = slot->fault.eip;
        result.stack_address = slot->fault.address;
        result.stack_error = slot->fault.error;
        result.step = 6;
        next(bad_loop, pool, 100);
        return;
    }
    result.loop_result = slot->result;
    result.step = 7;
    result.finished = 1;
}

/* ---- memory types: changed here on core 0, then read on a worker ---- */

extern void read_pat(vc_u32 *out);
#pragma aux read_pat = ".586" "mov ecx, 277h" "rdmsr" "mov [edi], eax" "mov [edi+4], edx" \
    parm [edi] modify [eax ecx edx];
extern void write_pat(vc_u32 low, vc_u32 high);
#pragma aux write_pat = ".586" "mov ecx, 277h" "wrmsr" parm [eax] [edx] modify [ecx];

static void __cdecl worker_pat(void *arg)
{
    read_pat((vc_u32 *)arg);
}

/* Entry 7 is the top byte. Nothing uses it: Windows 98 does not know the PAT. */
void __cdecl vctestd_pat(vc_u32 change)
{
    static vc_u32 before[2];
    vc_u32 now[2];

    if (change) {
        read_pat(before);
        read_pat(now);
        write_pat(now[0], (now[1] & 0xFFFFFFul) | ((now[1] >> 24) == 1 ? 0 : 0x01000000ul));
    } else {
        write_pat(before[0], before[1]);
    }
}

void __cdecl vctestd_read_pat(vc_u32 *out)
{
    struct vc_submit one;
    struct vc_open_reply reply;
    vc_u32 mine;
    vc_u32 *memory;
    vc_u32 physical;
    vc_u32 from;
    vc_u32 i;

    read_pat(out);
    out[2] = out[3] = 0xFFFFFFFFul;
    table = vctestd_find();
    reply.bytes = sizeof reply;
    if (!table || table->open(VC_API_VERSION, &mine, &reply)) {
        return;
    }
    if (!table->alloc(mine, 4096, 0, (void **)&memory, &physical) &&
        !table->register_memory(mine, &test_code_start, &velcore_code_end - &test_code_start)) {
        for (i = 0; i < sizeof one / 4; i++) {
            ((vc_u32 *)&one)[i] = 0;
        }
        one.bytes = sizeof one;
        one.slot = VC_ANY_SLOT;
        one.fn = worker_pat;
        one.arg = memory;
        one.x87_control = 0x37F;
        one.mxcsr = 0x1F80;
        if (table->submit(mine, &one) == VC_PENDING) {
            for (from = cycles(); reply.slots[one.slot].state != VC_SLOT_FINISHED &&
                                  cycles() - from < 0x80000000ul;) {
            }
            if (reply.slots[one.slot].result == VC_DONE) {
                out[2] = memory[0];
                out[3] = memory[1];
            }
        }
    }
    table->close(mine);
}

static void failed(vc_u32 error)
{
    result.error = error;
    result.finished = 1;
}

void __cdecl vctestd_start(void)
{
    struct vc_open_reply reply;
    static VC_INFO info;
    vc_u32 error;

    if (opened) {
        return;
    }
    result.jobs = ROUNDS;
    core0 = processor();
    table = vctestd_find();
    if (!table || table->api_version != VC_API_VERSION) {
        failed(1);
        return;
    }
    reply.bytes = sizeof reply;
    info.bytes = sizeof info;
    error = table->open(VC_API_VERSION, &client, &reply);
    if (error) {
        failed(error);
        return;
    }
    opened = 1;
    result.step = 1;
    table->info(&info);
    cycles_per_us = info.cycles_per_us ? info.cycles_per_us : 1;
    error = table->register_memory(client, &test_code_start,
                                   &velcore_code_end - &test_code_start);
    if (!error) {
        error = table->register_memory(client, &velcore_data_start,
                                       &velcore_data_end - &velcore_data_start);
    }
    if (!error) {
        result.step = 2;
        error = table->alloc(client, WORDS * 4, VC_ALLOC_CONTIGUOUS, (void **)&pool,
                             &result.physical);
    }
    if (error) {
        failed(error);
        return;
    }
    result.buffer = (vc_u32)pool;
    result.page_entry = vctestd_page_entry(pool);
    result.step = 3;
    next(work, pool, 0);
}

void __cdecl vctestd_stop(void)
{
    result.finished = 1;
    if (opened) {
        table->close(client);
        opened = 0;
    }
}

void __cdecl vctestd_result(vc_u32 *out, vc_u32 bytes)
{
    const vc_u32 *from = (const vc_u32 *)&result;
    vc_u32 i;

    for (i = 0; bytes >= sizeof result && i < sizeof result / 4; i++) {
        out[i] = from[i];
    }
}
