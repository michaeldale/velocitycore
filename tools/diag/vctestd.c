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
extern void cpuid1(vc_u32 *out);
#pragma aux cpuid1 = ".586" "mov eax, 1" "cpuid" "mov [edi], eax" "mov [edi+4], ebx" \
    "mov [edi+8], ecx" "mov [edi+12], edx" parm [edi] modify [eax ebx ecx edx];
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

/*
 * ---- write-combined memory on a worker ----
 *
 * A stand-in for a display driver's aperture: 16 fixed system pages, typed WC
 * the way Velocity9x types the HD 4600's aperture (its record of 28 Oct 2026):
 * a PAT entry set to WC and the pages' PTEs selecting it. Here it is entry 7
 * (PAT, PCD and PWT set), which Windows 98 never selects. MTRRs keep RAM WB, and
 * PAT WC over MTRR WB is WC (SDM vol. 3, table 11-7).
 *
 * The type a processor has for the pages is seen in the time a 64 KB write
 * takes: uncached, each store is its own bus write; write-combined, they go
 * out in lines. Nothing else here can read a worker's effective type.
 */
#define WC_PAGES 16
#define WC_BYTES (WC_PAGES * 4096ul)
#define ENTRY7 0x98ul /* PAT, PCD, PWT */

extern vc_u32 __cdecl vctestd_allocate(vc_u32 pages, vc_u32 *handle);
extern void __cdecl vctestd_free(vc_u32 handle);
extern vc_u32 __cdecl vctestd_map(vc_u32 physical);

/* Fills `words` words with `value`, drains the write-combining buffers with
 * CPUID, which serialises, and gives the cycles taken. */
extern vc_u32 fill_timed(vc_u32 *to, vc_u32 words, vc_u32 value);
#pragma aux fill_timed = ".586" "rdtsc" "mov esi, eax" "mov eax, ebx" "cld" "rep stosd" \
    "xor eax, eax" "cpuid" "rdtsc" "sub eax, esi" parm [edi] [ecx] [ebx] value [eax] \
    modify [ebx ecx edx esi edi];
extern void flush_caches(void);
#pragma aux flush_caches = ".486p" "wbinvd";
extern void forget_page(vc_u32 linear);
#pragma aux forget_page = ".486p" "invlpg [eax]" parm [eax];
extern vc_u32 read_cr3(void);
#pragma aux read_cr3 = ".386p" "mov eax, cr3" value [eax];
extern vc_u32 interrupts_off(void);
#pragma aux interrupts_off = "pushfd" "cli" "pop eax" value [eax];
extern void interrupts_back(vc_u32 flags);
#pragma aux interrupts_back = "push eax" "popfd" parm [eax];

struct wc_job {
    vc_u32 *buffer;
    vc_u32 value;
    vc_u32 cycles;
    vc_u32 pat[2];
};

static void __cdecl worker_wc(void *arg)
{
    struct wc_job *job = (struct wc_job *)arg;

    read_pat(job->pat);
    fill_timed(job->buffer, WC_BYTES / 4, job->value); /* the first touches the TLB */
    job->cycles = fill_timed(job->buffer, WC_BYTES / 4, job->value);
}

/* The best of three, so that an interrupt does not count. */
static vc_u32 time_here(vc_u32 *buffer, vc_u32 value)
{
    vc_u32 best = 0xFFFFFFFFul;
    vc_u32 i;

    for (i = 0; i < 3; i++) {
        vc_u32 took = fill_timed(buffer, WC_BYTES / 4, value);

        if (took < best) {
            best = took;
        }
    }
    return best;
}

static int run_on_worker(vc_u32 mine, const struct vc_open_reply *reply, struct wc_job *job)
{
    static struct vc_submit one;
    vc_u32 best = 0xFFFFFFFFul;
    vc_u32 from;
    vc_u32 i;
    vc_u32 r;

    for (r = 0; r < 3; r++) {
        for (i = 0; i < sizeof one / 4; i++) {
            ((vc_u32 *)&one)[i] = 0;
        }
        one.bytes = sizeof one;
        one.slot = VC_ANY_SLOT;
        one.fn = worker_wc;
        one.arg = job;
        one.x87_control = 0x37F;
        one.mxcsr = 0x1F80;
        if (table->submit(mine, &one) != VC_PENDING) {
            return 0;
        }
        for (from = cycles(); reply->slots[one.slot].state != VC_SLOT_FINISHED &&
                              cycles() - from < 0x80000000ul;) {
        }
        if (reply->slots[one.slot].result != VC_DONE) {
            return 0;
        }
        reply->slots[one.slot].state = VC_SLOT_FREE;
        if (job->cycles < best) {
            best = job->cycles;
        }
    }
    job->cycles = best;
    return 1;
}

/* Asks until the workers have core 0's settings, for up to about a second. */
static int give_types(vc_u32 mine)
{
    vc_u32 begin = 1;
    vc_u32 i;

    for (i = 0; i < 1000; i++) {
        vc_u32 from = cycles();

        if (table->memory_types(mine, begin) == 0) {
            return 1;
        }
        begin = 0;
        while (cycles() - from < cycles_per_us * 1000ul) {
        }
    }
    table->memory_types(mine, 2);
    return 0;
}

/* Sets or clears the entry-7 bits of the pages' PTEs in Windows' own table,
 * found from CR3, after checking it against _CopyPageTable. */
static int type_pages(vc_u32 linear, vc_u32 bits)
{
    vc_u32 *directory = (vc_u32 *)vctestd_map(read_cr3() & 0xFFFFF000ul);
    vc_u32 *pages;
    vc_u32 flags;
    vc_u32 i;

    if (!directory || !(directory[linear >> 22] & 1) || (directory[linear >> 22] & 0x80)) {
        return 0;
    }
    pages = (vc_u32 *)vctestd_map(directory[linear >> 22] & 0xFFFFF000ul);
    if (!pages || (linear >> 22) != ((linear + WC_BYTES - 1) >> 22)) {
        return 0;
    }
    pages += (linear >> 12) & 1023;
    for (i = 0; i < WC_PAGES; i++) {
        if (pages[i] != vctestd_page_entry((void *)(linear + i * 4096))) {
            return 0;
        }
    }
    flags = interrupts_off();
    flush_caches(); /* nothing of these pages stays in a cache as WB */
    for (i = 0; i < WC_PAGES; i++) {
        pages[i] = (pages[i] & ~ENTRY7) | bits;
        forget_page(linear + i * 4096);
    }
    flush_caches();
    interrupts_back(flags);
    return 1;
}

/* Entry 7 to `type` on core 0, as the SDM's sequence asks: caches flushed
 * before and after (vol. 3, 11.12.4). */
static void set_entry7(vc_u32 type)
{
    vc_u32 pat[2];
    vc_u32 flags = interrupts_off();

    read_pat(pat);
    flush_caches();
    write_pat(pat[0], (pat[1] & 0x00FFFFFFul) | (type << 24));
    flush_caches();
    interrupts_back(flags);
}

void __cdecl vctestd_wc(struct vctestd_wc *out)
{
    struct vc_open_reply reply;
    struct wc_job *job = 0;
    static VC_INFO info;
    vc_u32 handle = 0;
    vc_u32 *buffer;
    vc_u32 r[4];
    vc_u32 mine = 0;
    vc_u32 physical;
    vc_u32 i;
    int open = 0;
    int typed = 0;
    int registered = 0;

    for (i = 0; i < sizeof *out / 4; i++) {
        ((vc_u32 *)out)[i] = 0;
    }
    cpuid1(r);
    if (!(r[3] & 0x10000ul) || !(r[3] & 0x20ul)) {
        out->error = 1; /* no PAT, or no MSRs */
        return;
    }
    read_pat(out->pat);
    table = vctestd_find();
    reply.bytes = sizeof reply;
    info.bytes = sizeof info;
    if (!table || table->open(VC_API_VERSION, &mine, &reply)) {
        out->error = 2;
        return;
    }
    open = 1;
    table->info(&info);
    cycles_per_us = info.cycles_per_us ? info.cycles_per_us : 1;
    buffer = (vc_u32 *)vctestd_allocate(WC_PAGES, &handle);
    if (!buffer || table->alloc(mine, 4096, 0, (void **)&job, &physical) ||
        table->register_memory(mine, &test_code_start, &velcore_code_end - &test_code_start)) {
        out->error = 3;
        goto done;
    }
    job->buffer = buffer;

    /* WB as allocated, here and on a worker. */
    out->core0_wb = time_here(buffer, 1);
    if (table->register_memory(mine, buffer, WC_BYTES)) {
        out->error = 4;
        goto done;
    }
    job->value = 2;
    if (!run_on_worker(mine, &reply, job)) {
        out->error = 5;
        goto done;
    }
    out->worker_wb = job->cycles;
    table->unregister_memory(mine, buffer);

    /* Typed for entry 7, still UC. */
    if (!type_pages((vc_u32)buffer, ENTRY7)) {
        out->error = 6;
        goto done;
    }
    typed = 1;
    out->page_entry = vctestd_page_entry(buffer);
    out->core0_uc = time_here(buffer, 3);

    /* Entry 7 to WC on core 0 only, then registered: a display driver that
     * changed the PAT and did not call vcMemoryTypesChanged. */
    set_entry7(1);
    out->core0_wc = time_here(buffer, 4);
    if (table->register_memory(mine, buffer, WC_BYTES)) {
        out->error = 7;
        goto done;
    }
    registered = 1;
    job->value = 5;
    if (!run_on_worker(mine, &reply, job)) {
        out->error = 8;
        goto done;
    }
    out->worker_before = job->cycles;
    out->worker_pat_before = job->pat[1];

    /* And after it. */
    if (!give_types(mine)) {
        out->error = 9;
        goto done;
    }
    job->value = 0x5A5A0000ul;
    if (!run_on_worker(mine, &reply, job)) {
        out->error = 10;
        goto done;
    }
    out->worker_after = job->cycles;
    out->worker_pat_after = job->pat[1];
    for (i = 0; i < WC_BYTES / 4; i++) {
        out->seen_on_core0 += buffer[i] == 0x5A5A0000ul;
    }

done:
    if (registered) {
        table->unregister_memory(mine, buffer);
    }
    if (typed) {
        type_pages((vc_u32)buffer, 0);
    }
    set_entry7(out->pat[1] >> 24);
    if (open) {
        give_types(mine); /* the workers' entry 7 back as well */
        table->close(mine);
    }
    if (handle) {
        vctestd_free(handle);
    }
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
