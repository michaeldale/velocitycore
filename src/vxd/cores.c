/*
 * Starts, wakes and stops the other processors. Runs in VELCORE.VXD on core 0.
 *
 * The order and waits follow Intel SDM vol. 3, "MP Initialization Protocol".
 * Each core is started by itself, never by broadcast. Windows may have left
 * core 0's local APIC switched off and must find it that way again, so it is
 * on only while one IPI is sent, with interrupts off.
 */
#include "cores.h"
#include "blobs.h" /* start16_code and worker32_code, made by build.ps1 */

#define DEFAULT_WAIT_US 100000ul
#define INIT_WAIT_US 10000ul
#define SECOND_START_US 200ul
#define STOP_WAIT_US 100000ul
#define PING_WAIT_US 100000ul
#define SLOWEST_CLOCK 6000ul /* cycles in a microsecond, if it cannot be measured */

#define APIC_VERSION 0x30
#define APIC_COMMAND_LOW 0x300
#define APIC_COMMAND_HIGH 0x310
#define IPI_INIT 0x4500ul
#define IPI_STARTUP 0x4600ul
#define IPI_NMI 0x4400ul

/* Pages of the locked block. Workers follow, two pages each. */
#define PAGE_DIRECTORY 0
#define PAGE_TABLES 1
#define PAGE_TABLE_COUNT 4
#define PAGE_SHARED 5
#define PAGE_CODE 6
#define PAGE_WORKERS 7

extern void cpuid(vc_u32 leaf, vc_u32 subleaf, vc_u32 *out);
#pragma aux cpuid = \
    ".586" "cpuid" "mov [edi], eax" "mov [edi+4], ebx" "mov [edi+8], ecx" \
    "mov [edi+12], edx" parm [eax] [ecx] [edi] modify [eax ebx ecx edx];
extern void read_msr(vc_u32 number, vc_u32 *out);
#pragma aux read_msr = ".586" "rdmsr" "mov [edi], eax" "mov [edi+4], edx" \
    parm [ecx] [edi] modify [eax edx];
extern void write_msr(vc_u32 number, vc_u32 low, vc_u32 high);
#pragma aux write_msr = ".586" "wrmsr" parm [ecx] [eax] [edx];
extern vc_u32 cycles(void);
#pragma aux cycles = ".586" "rdtsc" value [eax] modify [edx];
extern vc_u32 interrupts_off(void);
#pragma aux interrupts_off = "pushfd" "pop eax" "cli" value [eax];
extern void interrupts_back(vc_u32 flags);
#pragma aux interrupts_back = "push eax" "popfd" parm [eax];
extern vc_u32 flags_after(vc_u32 change);
#pragma aux flags_after = "pushfd" "pop eax" "mov edx, eax" "xor eax, ecx" \
    "push eax" "popfd" "pushfd" "pop eax" "push edx" "popfd" "xor eax, edx" \
    parm [ecx] value [eax] modify [edx];
extern void relax(void);
#pragma aux relax = 0xF3 0x90;

static struct velcore_cores_report report;
static struct vc_choice choice;
static struct vc_cpuid processor;
static struct vc_cpu_list processors;
static vc_u32 table_source;
static int discovered;
static int working; /* a start or stop is under way */

static volatile vc_u32 *apic;
static vc_u32 apic_base[2];

static vc_u8 *block;
static vc_u32 block_physical;
static vc_u32 block_handle;
static vc_u8 *start_page;
static vc_u32 start_physical;
static vc_u32 start_handle;
static struct velcore_start *start;
static vc_u32 first_worker_page;

static void copy(void *to, const void *from, vc_u32 bytes)
{
    vc_u8 *t = (vc_u8 *)to;
    const vc_u8 *f = (const vc_u8 *)from;

    while (bytes--) {
        *t++ = *f++;
    }
}

static void clear(void *to, vc_u32 bytes)
{
    vc_u8 *t = (vc_u8 *)to;

    while (bytes--) {
        *t++ = 0;
    }
}

static struct velcore_worker *worker(vc_u32 index)
{
    return (struct velcore_worker *)(block + (first_worker_page + index * 2) * 4096);
}

/* ---- time ---- */

/* Windows' clock can stall in a VM, so the result is kept within reason. */
static void measure_clock(void)
{
    vc_u32 from = cycles();
    vc_u32 tick = velcore_milliseconds();
    vc_u32 began;
    vc_u32 now;

    report.cycles_per_us = SLOWEST_CLOCK;
    while ((now = velcore_milliseconds()) == tick) {
        if (cycles() - from > SLOWEST_CLOCK * 100000ul) {
            return;
        }
    }
    began = now;
    from = cycles();
    while ((now = velcore_milliseconds()) - began < 20) {
        if (cycles() - from > SLOWEST_CLOCK * 200000ul) {
            return;
        }
    }
    report.cycles_per_us = (cycles() - from) / ((now - began) * 1000ul);
    if (report.cycles_per_us > SLOWEST_CLOCK || report.cycles_per_us == 0) {
        report.cycles_per_us = SLOWEST_CLOCK;
    }
}

static int passed(vc_u32 from, vc_u32 us)
{
    return cycles() - from >= us * report.cycles_per_us;
}

static void wait_us(vc_u32 us)
{
    vc_u32 from = cycles();

    while (!passed(from, us)) {
        relax();
    }
}

/* ---- core 0's local APIC ---- */

static int send_ipi(vc_u32 apic_id, vc_u32 command)
{
    vc_u32 flags = interrupts_off();
    vc_u32 tries;

    if (!(apic_base[0] & 0x800ul)) {
        write_msr(0x1B, apic_base[0] | 0x800ul, apic_base[1]);
    }
    apic[APIC_COMMAND_HIGH / 4] = apic_id << 24;
    apic[APIC_COMMAND_LOW / 4] = command;
    for (tries = 0; tries < 100000ul; tries++) {
        if (!(apic[APIC_COMMAND_LOW / 4] & 0x1000ul)) {
            break; /* delivered */
        }
        relax();
    }
    if (!(apic_base[0] & 0x800ul)) {
        write_msr(0x1B, apic_base[0], apic_base[1]);
    }
    interrupts_back(flags);
    return tries < 100000ul;
}

static vc_u32 open_apic(void)
{
    vc_u32 now[2];
    vc_u32 flags;
    vc_u32 version;

    read_msr(0x1B, apic_base);
    if (apic_base[0] & 0x400ul) {
        return VELCORE_X2APIC;
    }
    report.apic_was_on = (apic_base[0] >> 11) & 1;
    if (!apic) {
        apic = (volatile vc_u32 *)velcore_map_physical(apic_base[0] & 0xFFFFF000ul,
                                                       4096);
        if (!apic) {
            return VELCORE_NO_MEMORY;
        }
    }
    flags = interrupts_off();
    if (!report.apic_was_on) {
        write_msr(0x1B, apic_base[0] | 0x800ul, apic_base[1]);
    }
    read_msr(0x1B, now);
    version = apic[APIC_VERSION / 4];
    if (!report.apic_was_on) {
        write_msr(0x1B, apic_base[0], apic_base[1]);
    }
    interrupts_back(flags);
    report.apic_version = version;
    /* Integrated APICs are version 10h to 1Fh. All ones: nothing is there. */
    if (!(now[0] & 0x800ul) || (version & 0xF0ul) != 0x10ul) {
        return VELCORE_NO_APIC;
    }
    return VELCORE_OK;
}

/* ---- finding the processors, once ---- */

static int read_physical(vc_u32 address, void *out, vc_u32 bytes)
{
    /* These mappings cannot be freed, which is why this runs only once. */
    void *from = velcore_map_physical(address, bytes);

    if (!from) {
        return 0;
    }
    copy(out, from, bytes);
    return 1;
}

static vc_u32 discover(void)
{
    vc_u32 r[4];
    vc_u8 *rom;
    vc_u32 at;

    if (discovered) {
        return VELCORE_OK;
    }
    /* EFLAGS bit 21 can be changed only if there is a CPUID instruction. */
    if (!flags_after(0x200000ul)) {
        return VELCORE_NO_CPUID;
    }
    clear(&processor, sizeof processor);
    cpuid(0, 0, r);
    processor.max_leaf = r[0];
    processor.vendor[0] = r[1];
    processor.vendor[1] = r[3];
    processor.vendor[2] = r[2];
    cpuid(1, 0, processor.leaf1);
    /* Time-stamp counter and MSRs, and family 6 or later for the APIC base. */
    if ((processor.leaf1[3] & 0x30ul) != 0x30ul ||
        ((processor.leaf1[0] >> 8) & 15ul) < 6) {
        return VELCORE_NO_CPUID;
    }
    if (processor.max_leaf >= 4) {
        cpuid(4, 0, r);
        processor.leaf4_eax = r[0];
    }
    if (processor.max_leaf >= 11) {
        cpuid(11, 0, processor.leaf0b);
    }
    cpuid(0x80000000ul, 0, r);
    if (r[0] >= 0x80000000ul && r[0] < 0x80010000ul) {
        processor.amd_max_leaf = r[0];
    }
    if (processor.amd_max_leaf >= 0x8000001Eul) {
        cpuid(0x8000001Eul, 0, r);
        processor.amd_leaf1e_ebx = r[1];
    }
    report.boot_apic_id = processor.leaf1[1] >> 24;
    table_source = vc_find_processors(read_physical, &processors);

    /* HLT, then a jump back to it, somewhere in the BIOS. */
    rom = (vc_u8 *)velcore_map_physical(0xF0000ul, 0x10000ul);
    if (rom) {
        for (at = 0; at < 0xFFFDul; at++) {
            if (rom[at] == 0xF4 && rom[at + 1] == 0xEB && rom[at + 2] == 0xFD) {
                report.rom_halt = 0xF0000ul + at;
                break;
            }
        }
    }
    measure_clock();
    discovered = 1;
    return VELCORE_OK;
}

/* ---- memory ---- */

/* Maps one page for the workers, for ring 0 only. Nothing else is mapped. */
static int map_page(vc_u32 linear, vc_u32 physical)
{
    vc_u32 *directory = (vc_u32 *)(block + PAGE_DIRECTORY * 4096);
    vc_u32 slot = linear >> 22;
    vc_u32 i;

    if (!directory[slot]) {
        for (i = 0; i < PAGE_TABLE_COUNT; i++) {
            vc_u32 page = (block_physical + (PAGE_TABLES + i) * 4096) | 3;
            vc_u32 used;

            for (used = 0; used < 1024 && directory[used] != page; used++) {
            }
            if (used == 1024) {
                directory[slot] = page;
                break;
            }
        }
        if (i == PAGE_TABLE_COUNT) {
            return 0;
        }
    }
    ((vc_u32 *)(block + ((directory[slot] & 0xFFFFF000ul) - block_physical)))
        [(linear >> 12) & 1023] = (physical & 0xFFFFF000ul) | 3;
    return 1;
}

static void describe(vc_u32 *entry, vc_u32 base, vc_u32 limit, vc_u32 access)
{
    entry[0] = (base << 16) | (limit & 0xFFFFul);
    entry[1] = (base & 0xFF000000ul) | (access & 0xF0FF00ul) | (limit & 0xF0000ul) |
               ((base >> 16) & 0xFFul);
}

static void add_setting(struct velcore_shared *shared, vc_u32 number)
{
    vc_u32 value[2];

    if (shared->settings < MAX_SETTINGS) {
        read_msr(number, value);
        shared->setting[shared->settings].number = number;
        shared->setting[shared->settings].low = value[0];
        shared->setting[shared->settings].high = value[1];
        shared->settings++;
    }
}

/* PAT and MTRRs of core 0. 2FFh, which switches the MTRRs on, must be last. */
static void note_settings(struct velcore_shared *shared)
{
    static const vc_u16 fixed[] = {
        0x250, 0x258, 0x259, 0x268, 0x269, 0x26A, 0x26B, 0x26C, 0x26D, 0x26E, 0x26F
    };
    vc_u32 capabilities[2];
    vc_u32 i;

    shared->settings = 0;
    if (!(processor.leaf1[3] & 0x1000ul)) {
        return;
    }
    if (processor.leaf1[3] & 0x10000ul) {
        add_setting(shared, 0x277);
    }
    read_msr(0xFE, capabilities);
    if (capabilities[0] & 0x100ul) {
        for (i = 0; i < sizeof fixed / sizeof fixed[0]; i++) {
            add_setting(shared, fixed[i]);
        }
    }
    for (i = 0; i < (capabilities[0] & 0xFFul) * 2 && i < 24; i++) {
        add_setting(shared, 0x200 + i);
    }
    add_setting(shared, 0x2FF);
}

static void release_memory(void)
{
    if (block_handle) {
        velcore_free(block_handle);
    }
    if (start_handle) {
        velcore_free(start_handle);
    }
    block = 0;
    block_handle = 0;
    start_page = 0;
    start_handle = 0;
}

static int prepare_memory(vc_u32 count)
{
    const vc_u32 *code = (const vc_u32 *)worker32_code;
    struct velcore_shared *shared;
    vc_u32 pages = PAGE_WORKERS + 1 + count * 2;
    vc_u32 code_linear;
    vc_u32 i;

    block = (vc_u8 *)velcore_allocate(pages, 0xFFFFFul, &block_physical, &block_handle);
    start_page = (vc_u8 *)velcore_allocate(1, 0x9Ful, &start_physical, &start_handle);
    if (!block || !start_page || start_physical >= 0xA0000ul) {
        release_memory();
        return 0;
    }
    clear(block, pages * 4096);
    clear(start_page, 4096);
    /* A worker finds its structure from its stack pointer, so 8 KB aligned. */
    first_worker_page = PAGE_WORKERS;
    if (((vc_u32)block + PAGE_WORKERS * 4096) & 4096) {
        first_worker_page++;
    }
    for (i = 0; i < pages; i++) {
        if (!map_page((vc_u32)block + i * 4096, block_physical + i * 4096)) {
            release_memory();
            return 0;
        }
    }
    if (!map_page(start_physical, start_physical)) {
        release_memory();
        return 0;
    }

    code_linear = (vc_u32)block + PAGE_CODE * 4096;
    copy((void *)code_linear, worker32_code, sizeof worker32_code);
    shared = (struct velcore_shared *)(block + PAGE_SHARED * 4096);
    describe(shared->gdt[1], 0, 0xFFFFFul, 0xC09A00ul);             /* code */
    describe(shared->gdt[2], 0, 0xFFFFFul, 0xC09200ul);             /* data */
    describe(shared->gdt[3], start_physical, 0xFFFFul, 0x009A00ul); /* 16-bit */
    describe(shared->gdt[4], start_physical, 0xFFFFul, 0x009200ul);
    for (i = 0; i < 32; i++) {
        vc_u32 handler = code_linear + (i == 2 ? code[2] : code[1] + i * 16);

        shared->idt[i][0] = 0x80000ul | (handler & 0xFFFFul);
        shared->idt[i][1] = (handler & 0xFFFF0000ul) | 0x8E00ul;
    }
    shared->back16_offset = START_BACK16;
    shared->back16_selector = 0x18;
    note_settings(shared);

    copy(start_page, start16_code, sizeof start16_code);
    start = (struct velcore_start *)(start_page + START_PARAMETERS);
    start->gdt_limit = sizeof shared->gdt - 1;
    start->gdt_base = (vc_u32)shared->gdt;
    start->idt_limit = sizeof shared->idt - 1;
    start->idt_base = (vc_u32)shared->idt;
    start->cr3 = block_physical;
    start->cr0 = 0x80010031ul; /* paging, write protect, FPU errors, protection */
    start->entry = code_linear + code[0];
    start->real_segment = (vc_u16)(start_physical >> 4);
    if (report.rom_halt) {
        start->rom_offset = (vc_u16)(report.rom_halt - 0xF0000ul);
        start->rom_segment = 0xF000;
    } else {
        start->rom_segment = (vc_u16)(start_physical >> 4); /* its own HLT loop */
    }
    return 1;
}

/* ---- starting ---- */

/* INIT, then up to two startup IPIs. Returns when the stage is reached. */
static int begin_core(vc_u32 apic_id, vc_u32 mode, vc_u32 wanted_stage,
                      vc_u32 limit_us, vc_u32 *took_us)
{
    vc_u32 from;
    vc_u32 second = 0;
    vc_u32 parked = start->parked;

    start->owner = 0;
    start->stage = 0;
    start->mode = mode;
    send_ipi(apic_id, IPI_INIT);
    wait_us(INIT_WAIT_US);
    from = cycles();
    send_ipi(apic_id, IPI_STARTUP | (start_physical >> 12));
    while (!passed(from, limit_us)) {
        if (mode ? start->parked != parked : start->stage >= wanted_stage) {
            *took_us = (cycles() - from) / report.cycles_per_us;
            return 1;
        }
        if (!second && start->stage == 0 && passed(from, SECOND_START_US)) {
            send_ipi(apic_id, IPI_STARTUP | (start_physical >> 12));
            second = 1;
        }
        relax();
    }
    return 0;
}

static vc_u32 start_cores(const struct velcore_start_request *request)
{
    vc_u32 result;
    vc_u32 limit_us = request->wait_us ? request->wait_us : DEFAULT_WAIT_US;
    vc_u32 r[4];
    vc_u32 i;

    if (report.running) {
        return VELCORE_OK;
    }
    result = discover();
    if (result != VELCORE_OK) {
        return result;
    }
    vc_choose_workers(&processors, table_source, &processor, report.boot_apic_id,
                      request->policy, request->limit, &choice);
    report.source = choice.source;
    report.left_out = choice.left_out;
    report.count = 0;
    if (choice.count == 0) {
        return VELCORE_ONE_CORE;
    }
    result = open_apic();
    if (result != VELCORE_OK) {
        return result;
    }
    /* A block kept from a stop that failed is never reused. */
    if (!prepare_memory(choice.count)) {
        return VELCORE_NO_MEMORY;
    }
    /* A line size of zero, which QEMU gives, means MONITOR does not work. */
    report.mwait = 0;
    if ((processor.leaf1[2] & 8) && processor.max_leaf >= 5 &&
        request->sleep != VELCORE_SLEEP_HALT) {
        cpuid(5, 0, r);
        report.mwait = ((r[0] & 0xFFFFul) != 0 && (r[1] & 0xFFFFul) != 0 &&
                        (r[1] & 0xFFFFul) <= 128) ||
                       request->sleep == VELCORE_SLEEP_MWAIT;
    }

    report.count = choice.count;
    report.forced = 0;
    for (i = 0; i < choice.count; i++) {
        struct velcore_worker *w = worker(i);
        struct velcore_worker_report *out = &report.worker[i];

        clear(out, sizeof *out);
        out->apic_id = choice.apic_id[i];
        out->kind = choice.kind[i];
        w->state = VELCORE_WORKER_STARTING;
        w->use_mwait = report.mwait;
        w->shared = (vc_u32)(block + PAGE_SHARED * 4096);
        w->start = start_physical;
        start->worker = (vc_u32)w;
        if (begin_core(choice.apic_id[i], 0, 3, limit_us, &out->start_us)) {
            report.running++;
            if (out->start_us > report.slowest_start_us) {
                report.slowest_start_us = out->start_us;
            }
            out->stage = 3;
        } else {
            vc_u32 ignored;

            out->stage = start->stage;
            w->state = VELCORE_WORKER_NONE;
            /* It may still be on its way. Send it to the ROM, or, if it does
             * not react to that either, leave it waiting for a startup IPI. */
            if (!begin_core(choice.apic_id[i], 1, 0, INIT_WAIT_US, &ignored)) {
                send_ipi(choice.apic_id[i], IPI_INIT);
            }
        }
    }
    report.starts++;
    if (report.running == 0) {
        wait_us(1000);
        release_memory();
        return VELCORE_NO_ANSWER;
    }
    return VELCORE_OK;
}

/* ---- running workers ---- */

static void ask(vc_u32 index, vc_u32 command)
{
    struct velcore_worker *w = worker(index);

    w->command = command;
    w->request++; /* this write wakes a worker in MWAIT */
    if (!w->use_mwait) {
        send_ipi(choice.apic_id[index], IPI_NMI);
    }
}

static int answered(vc_u32 index, vc_u32 limit_us, vc_u32 *took)
{
    struct velcore_worker *w = worker(index);
    vc_u32 from = cycles();

    while (w->done != w->request) {
        if (w->state == VELCORE_WORKER_FAULTED || passed(from, limit_us)) {
            return 0;
        }
        relax();
    }
    *took = cycles() - from;
    return 1;
}

static void refresh_report(void)
{
    vc_u32 i;

    report.bytes = sizeof report;
    for (i = 0; block && i < report.count; i++) {
        const struct velcore_worker *w = worker(i);
        struct velcore_worker_report *out = &report.worker[i];

        out->state = w->state;
        out->wakes = w->wakes;
        out->done = w->done;
        out->different = w->different;
        out->remaining = w->remaining;
        if (w->state == VELCORE_WORKER_IDLE && w->done != w->request) {
            out->state = VELCORE_WORKER_BUSY;
        }
        out->vector = w->vector;
        out->error = w->error;
        out->eip = w->eip;
        out->cr2 = w->cr2;
    }
}

/* ---- stopping ---- */

static vc_u32 stop_cores(void)
{
    vc_u32 result = VELCORE_OK;
    vc_u32 wanted = 0;
    vc_u32 i;

    if (!report.running) {
        return VELCORE_OK;
    }
    report.parked = 0;
    report.forced = 0;
    for (i = 0; i < report.count; i++) {
        struct velcore_worker *w = worker(i);
        vc_u32 before = start->parked;
        vc_u32 from;
        vc_u32 ignored;

        if (w->state == VELCORE_WORKER_NONE) {
            continue;
        }
        wanted++;
        /* One that faulted or is still busy cannot hear a request. */
        if (w->state == VELCORE_WORKER_IDLE && w->done == w->request) {
            ask(i, COMMAND_STOP);
            from = cycles();
            while (start->parked == before && !passed(from, STOP_WAIT_US)) {
                relax();
            }
        }
        if (start->parked == before) {
            report.forced++;
            begin_core(choice.apic_id[i], 1, 0, STOP_WAIT_US, &ignored);
        }
        if (start->parked != before) {
            report.parked++;
        } else {
            send_ipi(choice.apic_id[i], IPI_INIT); /* at least it runs nothing */
        }
    }
    refresh_report();
    for (i = 0; i < report.count; i++) {
        if (report.worker[i].state != VELCORE_WORKER_NONE) {
            report.worker[i].state = VELCORE_WORKER_STOPPED;
        }
    }
    report.running = 0;
    report.stops++;
    /* The count is raised one instruction before the jump to the ROM. */
    wait_us(1000);
    if (report.parked != wanted) {
        result = VELCORE_NOT_PARKED;
    }
    if (!report.rom_halt) {
        /* The cores sleep in the page itself, so that page is given up. */
        start_handle = 0;
        report.blocks_kept++;
    }
    release_memory();
    return result;
}

/* ---- called from velcore.asm ---- */

void __cdecl velcore_cores_stop(void)
{
    if (!working) {
        working = 1;
        report.result = stop_cores();
        working = 0;
    }
}

static vc_u32 control(vc_u32 code, const vc_u32 *in, vc_u32 in_bytes, vc_u32 *out,
                      vc_u32 out_bytes, vc_u32 *returned)
{
    struct velcore_start_request request;
    struct velcore_ping_result *ping = (struct velcore_ping_result *)out;

    switch (code) {
    case VELCORE_DIOC_CORES_START:
        if (in_bytes < sizeof request || in[0] != sizeof request) {
            return 87; /* ERROR_INVALID_PARAMETER */
        }
        copy(&request, in, sizeof request);
        report.result = start_cores(&request);
        return 0;
    case VELCORE_DIOC_CORES_STOP:
        report.result = stop_cores();
        return 0;
    case VELCORE_DIOC_CORES_REPORT:
        if (out_bytes < sizeof report) {
            return 122; /* ERROR_INSUFFICIENT_BUFFER */
        }
        if (report.running) {
            refresh_report();
        }
        report.bytes = sizeof report;
        copy(out, &report, sizeof report);
        *returned = sizeof report;
        return 0;
    case VELCORE_DIOC_CORES_PING:
        if (in_bytes < 4 || out_bytes < sizeof *ping || !report.running ||
            in[0] >= report.count || worker(in[0])->state != VELCORE_WORKER_IDLE ||
            worker(in[0])->done != worker(in[0])->request) {
            return 87;
        }
        ping->bytes = sizeof *ping;
        ping->cycles = 0;
        {
            vc_u32 index = in[0];
            vc_u32 from = cycles();
            vc_u32 took;

            ask(index, COMMAND_PING);
            ping->result = (vc_u32)answered(index, PING_WAIT_US, &took);
            if (ping->result) {
                ping->cycles = cycles() - from;
                took = ping->cycles / report.cycles_per_us;
                if (took > report.slowest_ping_us) {
                    report.slowest_ping_us = took;
                }
            }
        }
        *returned = sizeof *ping;
        return 0;
    case VELCORE_DIOC_CORES_BREAK:
        if (in_bytes < 8 || !report.running || in[0] >= report.count ||
            worker(in[0])->state != VELCORE_WORKER_IDLE ||
            (in[1] != VELCORE_BREAK_FAULT && in[1] != VELCORE_BREAK_HANG)) {
            return 87;
        }
        ask(in[0], in[1]);
        return 0;
    }
    return 1; /* ERROR_INVALID_FUNCTION */
}

vc_u32 __cdecl velcore_cores_control(vc_u32 code, const vc_u32 *in, vc_u32 in_bytes,
                                     vc_u32 *out, vc_u32 out_bytes, vc_u32 *returned)
{
    vc_u32 error;

    if (working) {
        return 170; /* ERROR_BUSY */
    }
    working = 1;
    error = control(code, in, in_bytes, out, out_bytes, returned);
    working = 0;
    return error;
}
