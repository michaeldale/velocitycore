/*
 * Starts, wakes and stops the other processors. Runs in VELCORE.VXD on core 0.
 *
 * The order and waits follow Intel SDM vol. 3, "MP Initialization Protocol".
 * Each core is started by itself, never by broadcast. Windows may have left
 * core 0's local APIC switched off and must find it that way again, so it is
 * on only while one IPI is sent, with interrupts off.
 */
#include "cores.h"
#include "velocitycore/w9xsmp.h"
#include "blobs.h" /* start16_code and worker32_code, made by build.ps1 */

#define DEFAULT_WAIT_US 100000ul
#define INIT_WAIT_US 10000ul
#define SECOND_START_US 200ul
#define STOP_WAIT_US 100000ul
#define PING_WAIT_US 100000ul
#define SLOWEST_CLOCK 6000ul /* cycles in a microsecond, if it cannot be measured */

#define APIC_ID 0x20
#define APIC_VERSION 0x30
#define APIC_COMMAND_LOW 0x300
#define APIC_COMMAND_HIGH 0x310
#define IPI_INIT 0x4500ul
#define IPI_STARTUP 0x4600ul
#define IPI_NMI 0x4400ul

#define FIRST_SPIN_US 50ul /* a worker on a real core looks for work this long first */

/* Pages of the locked block. Workers follow, WORKER_PAGES each. */
#define PAGE_SHARED 0
#define PAGE_CODE 1
#define PAGE_WORKERS 2

extern void cpuid(vc_u32 leaf, vc_u32 subleaf, vc_u32 *out);
#pragma aux cpuid = \
    ".586" "cpuid" "mov [edi], eax" "mov [edi+4], ebx" "mov [edi+8], ecx" \
    "mov [edi+12], edx" parm [eax] [ecx] [edi] modify [eax ebx ecx edx];
extern void read_msr(vc_u32 number, vc_u32 *out);
#pragma aux read_msr = ".586" "rdmsr" "mov [edi], eax" "mov [edi+4], edx" \
    parm [ecx] [edi] modify [eax edx];
extern void write_msr(vc_u32 number, vc_u32 low, vc_u32 high);
#pragma aux write_msr = ".586" "wrmsr" parm [ecx] [eax] [edx];
extern vc_u32 flags_after(vc_u32 change);
#pragma aux flags_after = "pushfd" "pop eax" "mov edx, eax" "xor eax, ecx" \
    "push eax" "popfd" "pushfd" "pop eax" "push edx" "popfd" "xor eax, edx" \
    parm [ecx] value [eax] modify [edx];
extern vc_u32 exchange(volatile vc_u32 *at, vc_u32 value);
#pragma aux exchange = "xchg [ecx], eax" parm [ecx] [eax] value [eax];
extern void monitor(vc_u32 at);
#pragma aux monitor = "xor ecx, ecx" "xor edx, edx" 0x0F 0x01 0xC8 parm [eax] \
    modify [ecx edx];
extern void mwait(void);
#pragma aux mwait = "xor eax, eax" "xor ecx, ecx" 0x0F 0x01 0xC9 modify [eax ecx];
extern vc_u32 read_flags(void);
#pragma aux read_flags = "pushfd" "pop eax" value [eax];
extern vc_u32 read_cr4(void);
#pragma aux read_cr4 = ".586" "mov eax, cr4" value [eax];

struct velcore_space velcore_base;

static struct velcore_cores_report report;
static struct vc_choice choice;
static struct vc_cpuid processor;
static struct vc_cpu_list processors;
static vc_u32 table_source;
static int discovered;
static int working; /* a start or stop is under way */
static struct {
    vc_u32 read;
    vc_u32 off;
    vc_u32 max_workers;
    vc_u32 threads;
} settings;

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
static vc_u32 block_pages;
static vc_u8 *stacks; /* ring 3 stacks, each with an unused page below it */
static vc_u32 stacks_handle;
static int base_ready;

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
    return (struct velcore_worker *)(block + (first_worker_page + index * WORKER_PAGES) * 4096);
}

/* ---- time ---- */

/* Windows' clock can stall in a VM, so the result is kept within reason. */
static void measure_clock(void)
{
    vc_u32 from = velcore_cycles();
    vc_u32 tick = velcore_milliseconds();
    vc_u32 began;
    vc_u32 now;

    report.cycles_per_us = SLOWEST_CLOCK;
    while ((now = velcore_milliseconds()) == tick) {
        if (velcore_cycles() - from > SLOWEST_CLOCK * 100000ul) {
            return;
        }
    }
    began = now;
    from = velcore_cycles();
    while ((now = velcore_milliseconds()) - began < 20) {
        if (velcore_cycles() - from > SLOWEST_CLOCK * 200000ul) {
            return;
        }
    }
    report.cycles_per_us = (velcore_cycles() - from) / ((now - began) * 1000ul);
    if (report.cycles_per_us > SLOWEST_CLOCK || report.cycles_per_us == 0) {
        report.cycles_per_us = SLOWEST_CLOCK;
    }
}

static int passed(vc_u32 from, vc_u32 us)
{
    return velcore_cycles() - from >= us * report.cycles_per_us;
}

static void wait_us(vc_u32 us)
{
    vc_u32 from = velcore_cycles();

    while (!passed(from, us)) {
        velcore_relax();
    }
}

/* ---- core 0's local APIC ---- */

static int send_ipi(vc_u32 apic_id, vc_u32 command)
{
    vc_u32 flags = velcore_interrupts_off();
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
        velcore_relax();
    }
    if (!(apic_base[0] & 0x800ul)) {
        write_msr(0x1B, apic_base[0], apic_base[1]);
    }
    velcore_interrupts_back(flags);
    return tries < 100000ul;
}

static vc_u32 open_apic(void)
{
    vc_u32 now[2];
    vc_u32 flags;
    vc_u32 version;
    vc_u32 id;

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
    flags = velcore_interrupts_off();
    if (!report.apic_was_on) {
        write_msr(0x1B, apic_base[0] | 0x800ul, apic_base[1]);
    }
    read_msr(0x1B, now);
    version = apic[APIC_VERSION / 4];
    id = apic[APIC_ID / 4] >> 24;
    if (!report.apic_was_on) {
        write_msr(0x1B, apic_base[0], apic_base[1]);
    }
    velcore_interrupts_back(flags);
    report.apic_version = version;
    /* Integrated APICs are version 10h to 1Fh. All ones: nothing is there. */
    if (!(now[0] & 0x800ul) || (version & 0xF0ul) != 0x10ul) {
        return VELCORE_NO_APIC;
    }
    report.boot_apic_id = vc_own_apic_id(&processors, id, processor.leaf1[1] >> 24);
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
    table_source = vc_find_processors(read_physical, &processors);
    /* CPUID's is a first guess. Before any core is started open_apic corrects it, and
     * here already if the APIC is on, so that the panel counts the cores right. */
    report.boot_apic_id = processor.leaf1[1] >> 24;
    if (processor.leaf1[3] & 0x200ul) { /* CPUID says so only while it is on */
        open_apic();
    }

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

/* The same of core 0, to tell a card's memory from the computer's. */
void velcore_read_memory_types(struct vc_memory_types *types)
{
    vc_u32 value[2];
    vc_u32 i;

    types->standard = 0;
    types->ranges = 0;
    if (!(processor.leaf1[3] & 0x1000ul)) {
        return;
    }
    read_msr(0x2FF, value);
    types->standard = value[0];
    read_msr(0xFE, value);
    types->ranges = value[0] & 0xFFul;
    if (types->ranges > VC_MAX_TYPE_RANGES) {
        types->ranges = VC_MAX_TYPE_RANGES;
    }
    for (i = 0; i < types->ranges; i++) {
        read_msr(0x200 + i * 2, &types->range[i][0]);
        read_msr(0x201 + i * 2, &types->range[i][2]);
    }
}

static void release_memory(void)
{
    vc_u32 i;

    if (base_ready) {
        for (i = 0; block && i < block_pages; i++) {
            velcore_space_unmap(&velcore_base, (vc_u32)block + i * 4096);
        }
        if (start_page) {
            velcore_space_unmap(&velcore_base, start_physical);
        }
    }
    if (block_handle) {
        velcore_free(block_handle);
    }
    if (start_handle) {
        velcore_free(start_handle);
    }
    if (stacks_handle) {
        velcore_free(stacks_handle);
    }
    block = 0;
    block_handle = 0;
    start_page = 0;
    start_handle = 0;
    stacks = 0;
    stacks_handle = 0;
}

/* The space an idle worker uses: the driver itself, because the workers run
 * its C code and use its data. Made once and kept. */
static int prepare_base(void)
{
    vc_u32 i;

    if (base_ready) {
        return 1;
    }
    if (!velcore_space_create(&velcore_base)) {
        return 0;
    }
    for (i = 0; i < 4; i += 2) {
        vc_u32 first = velcore_image[i] & 0xFFFFF000ul;
        vc_u32 pages = ((velcore_image[i + 1] - 1) >> 12) - (first >> 12) + 1;

        if (!velcore_space_mirror(&velcore_base, first, pages, SPACE_WRITE)) {
            velcore_space_destroy(&velcore_base);
            return 0;
        }
    }
    base_ready = 1;
    return 1;
}

/* Maps the locked block, for ring 0, but for the code page, which ring 3 may
 * read, and the pages below the stacks. */
static int map_block(struct velcore_space *space)
{
    vc_u32 i;

    for (i = 0; i < block_pages; i++) {
        vc_u32 in_worker = i - first_worker_page; /* large if before them */

        if (i >= first_worker_page && in_worker % WORKER_PAGES == WORKER_GUARD) {
            continue;
        }
        if (!velcore_space_map(space, (vc_u32)block + i * 4096, block_physical + i * 4096,
                               i == PAGE_CODE ? SPACE_USER : SPACE_WRITE)) {
            return 0;
        }
    }
    return 1;
}

int velcore_cores_attach(struct velcore_space *space)
{
    vc_u32 i;

    if (!report.running) {
        return 1;
    }
    if (!map_block(space)) {
        return 0;
    }
    for (i = 0; i < report.count; i++) {
        if (!velcore_space_mirror(space,
                                  (vc_u32)stacks + (i * (WORKER_STACK_PAGES + 1) + 1) * 4096,
                                  WORKER_STACK_PAGES, SPACE_WRITE | SPACE_USER)) {
            return 0;
        }
    }
    return 1;
}

void velcore_cores_detach(struct velcore_space *space)
{
    vc_u32 i;

    for (i = 0; block && i < block_pages; i++) {
        velcore_space_unmap(space, (vc_u32)block + i * 4096);
    }
    for (i = 0; stacks && i < report.count * (WORKER_STACK_PAGES + 1); i++) {
        velcore_space_unmap(space, (vc_u32)stacks + i * 4096);
    }
}

static void describe_tss(struct velcore_shared *shared, vc_u32 entry,
                         struct velcore_tss *tss)
{
    describe(shared->gdt[entry], (vc_u32)tss, sizeof *tss - 1, 0x008900ul);
    tss->io_map = (vc_u32)sizeof *tss << 16; /* none: ring 3 has no port access */
}

static void set_gate(struct velcore_worker *w, vc_u32 vector, vc_u32 handler,
                     vc_u32 type)
{
    w->idt[vector][0] = 0x80000ul | (handler & 0xFFFFul);
    w->idt[vector][1] = (handler & 0xFFFF0000ul) | type;
}

/* Everything a worker's structure needs before its core starts. */
static void prepare_worker(vc_u32 index)
{
    const vc_u32 *code = (const vc_u32 *)worker32_code;
    vc_u32 at = (vc_u32)block + PAGE_CODE * 4096;
    struct velcore_shared *shared = (struct velcore_shared *)(block + PAGE_SHARED * 4096);
    struct velcore_worker *w = worker(index);
    vc_u32 i;

    clear(w, sizeof *w);
    w->index = index;
    w->state = VELCORE_WORKER_STARTING;
    w->use_mwait = report.mwait;
    w->shared = (vc_u32)shared;
    w->start = start_physical;
    w->base_cr3 = velcore_base.physical;
    w->settings_seen = shared->generation; /* it starts with the present ones */
    /* In cycles: a count of PAUSEs would take ten times longer on some processors
     * than on others. A hyperthread sleeps at once: looking slows its sibling. */
    w->spin = choice.kind[index] == VC_KIND_CORE ? FIRST_SPIN_US * report.cycles_per_us : 0;
    w->begin = velcore_worker_begin;
    w->next = velcore_worker_next;
    w->finish = velcore_worker_finish;
    w->waiting = velcore_worker_waiting;
    w->job_return = at + code[CODE_HEADER_USER_RETURN];
    w->job_stack = (vc_u32)stacks + (index + 1) * (WORKER_STACK_PAGES + 1) * 4096 - 32;

    w->tr = (8 + index * 2) * 8;
    describe_tss(shared, 8 + index * 2, &w->tss);
    w->tss.ss0 = 0x10;
    w->tss.esp0 = (vc_u32)w + WORKER_PAGES * 4096;
    describe_tss(shared, 9 + index * 2, &w->tss2);
    w->tss2.cr3 = velcore_base.physical;
    w->tss2.eip = at + code[CODE_HEADER_DOUBLE_FAULT];
    w->tss2.eflags = 2;
    w->tss2.ebx = (vc_u32)w;
    w->tss2.esp = (vc_u32)w + 4096; /* unused end of the structure's page */
    w->tss2.cs = 8;
    w->tss2.ss = w->tss2.ds = w->tss2.es = 0x10;

    for (i = 0; i < 32; i++) {
        set_gate(w, i, at + (i == 2 ? code[2] : code[1] + i * 16), 0x8E00ul);
    }
    w->idt[8][0] = (w->tr + 8) << 16; /* a task gate */
    w->idt[8][1] = 0x8500ul;
    set_gate(w, VC_WORKER_INTERRUPT, at + code[CODE_HEADER_SERVICE], 0xEE00ul);
    start->worker = (vc_u32)w;
    start->idt_base = (vc_u32)w->idt;
}

static int prepare_memory(vc_u32 count)
{
    const vc_u32 *code = (const vc_u32 *)worker32_code;
    struct velcore_shared *shared;
    vc_u32 code_linear;

    if (!prepare_base()) {
        return 0;
    }
    /* Up to three pages are lost to put the workers on a 16 KB boundary. */
    block_pages = PAGE_WORKERS + WORKER_PAGES - 1 + count * WORKER_PAGES;
    block = (vc_u8 *)velcore_allocate(block_pages, 0xFFFFFul, &block_physical, &block_handle);
    start_page = (vc_u8 *)velcore_allocate(1, 0x9Ful, &start_physical, &start_handle);
    stacks = (vc_u8 *)velcore_allocate_apart(count * (WORKER_STACK_PAGES + 1), &stacks_handle);
    if (!block || !start_page || !stacks || start_physical >= 0xA0000ul) {
        release_memory();
        return 0;
    }
    clear(block, block_pages * 4096);
    clear(start_page, 4096);
    first_worker_page = PAGE_WORKERS;
    while (((vc_u32)block + first_worker_page * 4096) & (WORKER_PAGES * 4096 - 1)) {
        first_worker_page++;
    }
    if (!map_block(&velcore_base) ||
        !velcore_space_map(&velcore_base, start_physical, start_physical, SPACE_WRITE)) {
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
    describe(shared->gdt[5], 0, 0xFFFFFul, 0xC0FA00ul);             /* ring 3 code */
    describe(shared->gdt[6], 0, 0xFFFFFul, 0xC0F200ul);             /* ring 3 data */
    shared->back16_offset = START_BACK16;
    shared->back16_selector = 0x18;
    note_settings(shared);

    copy(start_page, start16_code, sizeof start16_code);
    start = (struct velcore_start *)(start_page + START_PARAMETERS);
    start->gdt_limit = sizeof shared->gdt - 1;
    start->gdt_base = (vc_u32)shared->gdt;
    start->idt_limit = 64 * 8 - 1;
    start->cr3 = velcore_base.physical;
    start->cr0 = 0x80010033ul; /* paging, write protect, FPU errors, FPU, protection */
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
    from = velcore_cycles();
    send_ipi(apic_id, IPI_STARTUP | (start_physical >> 12));
    while (!passed(from, limit_us)) {
        if (mode ? start->parked != parked : start->stage >= wanted_stage) {
            *took_us = (velcore_cycles() - from) / report.cycles_per_us;
            return 1;
        }
        if (!second && start->stage == 0 && passed(from, SECOND_START_US)) {
            send_ipi(apic_id, IPI_STARTUP | (start_physical >> 12));
            second = 1;
        }
        velcore_relax();
    }
    return 0;
}

/*
 * Others that start cores. Each would take ours away, or we theirs, without
 * notice: GLSMP starts every core by broadcast. Names from Glidulator
 * platform\win98\vxd\glsmp.asm (53210fd), smp.vxd vxd.h (eeca7fa) and APEMU.
 */
int velcore_cores_other_driver(void)
{
    return velcore_driver_loaded("GLSMP   ") || velcore_driver_loaded("SMP     ") ||
           velcore_driver_loaded("APBRIDGE");
}

/* One mapping, made once and kept, because it cannot be freed. */
static int read_dos_memory(vc_u32 address, void *out, vc_u32 bytes)
{
    static const vc_u8 *memory;

    if (!memory) {
        memory = (const vc_u8 *)velcore_map_physical(0, 0xA0000ul);
    }
    if (!memory || address >= 0xA0000ul || bytes > 0xA0000ul - address) {
        return 0;
    }
    copy(out, memory + address, bytes);
    return 1;
}

/*
 * w9xSMP takes the cores from DOS, so its block is there before this driver or
 * not at all, and one search is enough. It can let them go while Windows runs,
 * so a block that was found is read again. Its VxD only gives a game access to
 * the block and sends no interrupts (source/src/vxd/w9xsmp.asm, b697804): one
 * that is loaded after our start takes nothing, so only a start asks for it.
 */
static int w9xsmp_has_cores(void)
{
    static vc_u32 region;
    static int searched;

    if (!searched) {
        region = vc_find_w9xsmp(read_dos_memory);
        searched = 1;
    }
    return (region && vc_w9xsmp_holds(read_dos_memory, region)) ||
           velcore_driver_loaded("W9XSMP  ");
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
    if (velcore_cores_other_driver() || w9xsmp_has_cores()) {
        return VELCORE_OTHER_DRIVER;
    }
    result = discover();
    if (result != VELCORE_OK) {
        return result;
    }
    vc_choose_workers(&processors, table_source, &processor, report.boot_apic_id,
                      request->policy, request->limit, &choice);
    if (choice.count != 0) { /* a computer with one core is left alone */
        result = open_apic();
        if (result != VELCORE_OK) {
            return result;
        }
        /* Every core but this one is sent INIT, so it must be known which this one is
         * (docs/issues/2026-12-29-core-0-taken-for-a-worker-on-amd.md). */
        if (choice.source != VC_SOURCE_PROBE &&
            !vc_lists_processor(&processors, report.boot_apic_id)) {
            return VELCORE_NO_APIC;
        }
        vc_choose_workers(&processors, table_source, &processor, report.boot_apic_id,
                          request->policy, request->limit, &choice);
    }
    report.source = choice.source;
    report.left_out = choice.left_out;
    report.count = 0;
    if (choice.count == 0) {
        return VELCORE_ONE_CORE;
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
        prepare_worker(i);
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
    velcore_jobs_started();
    return VELCORE_OK;
}

/* ---- running workers ---- */

static void ask(vc_u32 index, vc_u32 command)
{
    struct velcore_worker *w = worker(index);

    w->command = command;
    if (w->use_mwait) {
        w->request++; /* this write is enough */
        return;
    }
    w->nmis_sent++; /* before the request: see `stop` in worker32.asm */
    w->request++;
    send_ipi(choice.apic_id[index], IPI_NMI);
}

static int answered(vc_u32 index, vc_u32 limit_us, vc_u32 *took)
{
    struct velcore_worker *w = worker(index);
    vc_u32 from = velcore_cycles();

    while (w->done != w->request) {
        if (w->state == VELCORE_WORKER_FAULTED || passed(from, limit_us)) {
            return 0;
        }
        velcore_relax();
    }
    *took = velcore_cycles() - from;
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
        if (w->state == VELCORE_WORKER_IDLE && (w->done != w->request || w->job)) {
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

    if (!report.running || velcore_jobs_taken()) {
        return VELCORE_OK;
    }
    velcore_jobs_stopping();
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
            from = velcore_cycles();
            while (start->parked == before && !passed(from, STOP_WAIT_US)) {
                velcore_relax();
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

vc_u32 velcore_cores_running(void)
{
    return report.running;
}

vc_u32 velcore_cores_count(void)
{
    return report.running ? report.count : 0;
}

struct velcore_worker *velcore_cores_worker(vc_u32 index)
{
    return worker(index);
}

vc_u32 velcore_cores_kind(vc_u32 index)
{
    return choice.kind[index];
}

/* Why there are no workers, or VELCORE_OK. */
vc_u32 velcore_cores_reason(void)
{
    if (report.running) {
        return VELCORE_OK;
    }
    return report.result == VELCORE_OK ? VELCORE_NOT_STARTED : report.result;
}

vc_u32 velcore_cores_mwait(void)
{
    return report.mwait;
}

/*
 * vcWaitFor. A program on core 0 waits for a worker that is the other
 * hyperthread of the same core. Spinning there, even with PAUSE, takes issue
 * slots the worker needs (28% on the Atom N280, Velocity9x 18 Dec 2026). In
 * MWAIT the thread gives them up until the word is written or an interrupt
 * comes (SDM vol. 2B, MWAIT: with IF set, interrupts end it; ECX 0).
 *
 * Only where the workers use MWAIT too: the same test of the processor, and a
 * machine set to HLT because MWAIT misbehaves is left alone. Windows does not
 * switch threads while one is in a VxD, so the time is capped and the library
 * calls again.
 */
#define WAIT_FOR_MOST_US 1000ul

int velcore_cores_can_wait(void)
{
    return report.mwait && velcore_cores_running() != 0;
}

vc_u32 velcore_cores_wait_for(vc_u32 address, vc_u32 value, vc_u32 us)
{
    const volatile vc_u32 *word = (const volatile vc_u32 *)address;
    vc_u32 from = velcore_cycles();
    vc_u32 entry = 0;
    vc_u32 limit;

    if (!velcore_cores_can_wait() || !(read_flags() & 0x200ul)) {
        return 50; /* ERROR_NOT_SUPPORTED. Without interrupts it may never end */
    }
    /* A word the program can read itself, in one page and in memory: a fault
     * here would be the caller's page in ring 0. */
    if ((address & 3) || !velcore_page_entries(address >> 12, 1, &entry) ||
        (entry & (SPACE_USER | 1)) != (SPACE_USER | 1)) {
        return 87; /* ERROR_INVALID_PARAMETER */
    }
    if (us > WAIT_FOR_MOST_US) {
        us = WAIT_FOR_MOST_US;
    }
    limit = us * report.cycles_per_us;
    for (;;) {
        monitor(address);
        if (*word == value) {
            return 0;
        }
        if (velcore_cycles() - from >= limit) {
            return 1460; /* ERROR_TIMEOUT */
        }
        mwait();
    }
}

vc_u32 velcore_cores_cycles_per_us(void)
{
    return report.cycles_per_us;
}

int velcore_cores_passed(vc_u32 from, vc_u32 us)
{
    return passed(from, us);
}

/* What a program may use on core 0. SSE only if Windows has switched it on. */
vc_u32 velcore_cores_boot_features(void)
{
    vc_u32 features = 0;

    if (discover() != VELCORE_OK) {
        return 0;
    }
    if (processor.leaf1[3] & 0x800000ul) {
        features |= VC_NEED_MMX;
    }
    if ((processor.leaf1[3] & 0x1000000ul) && (read_cr4() & 0x200ul)) {
        features |= (processor.leaf1[3] & 0x2000000ul ? VC_NEED_SSE : 0) |
                    (processor.leaf1[3] & 0x4000000ul ? VC_NEED_SSE2 : 0);
    }
    return features;
}

void velcore_cores_read_settings(void)
{
    settings.off = velcore_setting(VC_SETTING_OFF) != 0;
    settings.max_workers = velcore_setting(VC_SETTING_WORKERS);
    settings.threads = velcore_setting(VC_SETTING_THREADS);
    settings.read = 1;
}

static void usual_request(struct velcore_start_request *request)
{
    if (!settings.read) {
        velcore_cores_read_settings();
    }
    request->bytes = sizeof *request;
    request->policy = settings.threads == VC_THREADS_ALL ? VC_POLICY_ALL_THREADS
                                                         : VC_POLICY_CORES;
    request->limit = settings.max_workers && settings.max_workers < VC_MAX_WORKERS
                         ? settings.max_workers : VC_MAX_WORKERS;
    request->wait_us = 0;
    request->sleep = VELCORE_SLEEP_AUTO;
}

vc_u32 velcore_cores_start_default(void)
{
    struct velcore_start_request request;

    usual_request(&request);
    if (!working) {
        working = 1;
        report.result = settings.off ? VELCORE_SWITCHED_OFF : start_cores(&request);
        working = 0;
    }
    return report.result;
}

/* Looks at the processors without starting or changing any. */
void velcore_cores_status(struct vc_status *status)
{
    struct velcore_start_request request;
    vc_u32 result = discover();
    vc_u32 i;

    usual_request(&request);
    status->running = report.running;
    status->reason = report.running ? VELCORE_OK
                     : settings.off ? VELCORE_SWITCHED_OFF
                     : result != VELCORE_OK ? result : velcore_cores_reason();
    status->off = settings.off;
    status->max_workers = settings.max_workers;
    status->threads = settings.threads;
    status->cycles_per_us = report.cycles_per_us;
    status->mwait = report.mwait;
    if (result != VELCORE_OK) {
        return;
    }
    if (!report.running) { /* with running cores, `choice` is what they are */
        vc_choose_workers(&processors, table_source, &processor, report.boot_apic_id,
                          request.policy, request.limit, &choice);
        if (choice.count == 0 && !settings.off) {
            status->reason = VELCORE_ONE_CORE;
        }
    }
    status->found_by = choice.source;
    status->available = choice.count;
    status->left_out = choice.left_out;
    for (i = 0; i < choice.count; i++) {
        status->worker[i].kind = choice.kind[i];
    }
}

void velcore_cores_nudge(vc_u32 index)
{
    worker(index)->nmis_sent++;
    send_ipi(choice.apic_id[index], IPI_NMI);
}

void velcore_cores_job_added(void)
{
    struct velcore_shared *shared = (struct velcore_shared *)(block + PAGE_SHARED * 4096);
    vc_u32 i;

    shared->work++;
    /* A worker that is awake looks again before it sleeps. Otherwise wake one,
     * and mark it, so that the next job wakes another. Mark first: the worker
     * must set it again after it has looked. */
    for (i = 0; i < report.count; i++) {
        struct velcore_worker *w = worker(i);

        if (w->state == VELCORE_WORKER_IDLE && exchange(&w->asleep, 0)) {
            w->bell++;
            if (!w->use_mwait) {
                velcore_cores_nudge(i);
            }
            return;
        }
    }
}

/*
 * Another driver has started the cores for itself. They no longer run our code,
 * and from now on none of our interrupts may reach them. What they used stays
 * allocated, in case one of them is only about to be taken.
 */
void velcore_cores_abandon(void)
{
    report.running = 0;
    report.result = VELCORE_OTHER_DRIVER;
    report.blocks_kept++;
    block = 0;
    block_handle = 0;
    start_page = 0;
    start_handle = 0;
    stacks = 0;
    stacks_handle = 0;
}

void velcore_cores_halt(vc_u32 index)
{
    send_ipi(choice.apic_id[index], IPI_INIT);
    wait_us(100);
}

void velcore_cores_new_settings(void)
{
    struct velcore_shared *shared = (struct velcore_shared *)(block + PAGE_SHARED * 4096);

    note_settings(shared);
    shared->generation++; /* last: a worker reads the list when this changes */
}

int velcore_cores_have_settings(void)
{
    const struct velcore_shared *shared =
        (const struct velcore_shared *)(block + PAGE_SHARED * 4096);
    vc_u32 i;

    for (i = 0; report.running && i < report.count; i++) {
        if (worker(i)->state == VELCORE_WORKER_IDLE &&
            worker(i)->settings_seen != shared->generation) {
            return 0;
        }
    }
    return 1;
}

void velcore_cores_wake_all(void)
{
    vc_u32 i;

    ((struct velcore_shared *)(block + PAGE_SHARED * 4096))->work++;
    for (i = 0; i < report.count; i++) {
        struct velcore_worker *w = worker(i);

        if (w->state == VELCORE_WORKER_IDLE && exchange(&w->asleep, 0)) {
            w->bell++;
            if (!w->use_mwait) {
                velcore_cores_nudge(i);
            }
        }
    }
}

int velcore_cores_restart(vc_u32 index)
{
    vc_u32 took;
    int done;

    if (working || !report.running || velcore_cores_other_driver()) {
        return 0; /* a driver loaded since may have taken the core */
    }
    working = 1;
    velcore_cores_halt(index); /* what it uses is about to be cleared */
    prepare_worker(index);
    done = begin_core(choice.apic_id[index], 0, 3, DEFAULT_WAIT_US, &took);
    if (!done) {
        worker(index)->state = VELCORE_WORKER_FAULTED;
        send_ipi(choice.apic_id[index], IPI_INIT);
    }
    working = 0;
    return done;
}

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
        velcore_jobs_taken();
        if (in_bytes < 4 || out_bytes < sizeof *ping || !report.running ||
            in[0] >= report.count || worker(in[0])->state != VELCORE_WORKER_IDLE ||
            worker(in[0])->done != worker(in[0])->request) {
            return 87;
        }
        ping->bytes = sizeof *ping;
        ping->cycles = 0;
        {
            vc_u32 index = in[0];
            vc_u32 from = velcore_cycles();
            vc_u32 took;

            ask(index, COMMAND_PING);
            ping->result = (vc_u32)answered(index, PING_WAIT_US, &took);
            if (ping->result) {
                ping->cycles = velcore_cycles() - from;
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

    velcore_enter();
    error = 170; /* ERROR_BUSY */
    if (!working) { /* a worker may be being restarted */
        working = 1;
        error = control(code, in, in_bytes, out, out_bytes, returned);
        working = 0;
    }
    velcore_leave();
    return error;
}
