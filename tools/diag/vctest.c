/*
 * VCTEST.EXE: tests jobs and core threads through velcore.lib.
 *   VCTEST              every test below but the long ones
 *   VCTEST /only NAME   one of: basic registers faults needs threads memory
 *                       parallel kill vxd video speed interface types module
 *   VCTEST /quick       the first seven of those, a few seconds
 *   VCTEST /soak N      compare worker results with core 0 for N seconds while
 *                       a second copy uses more memory than the machine has.
 *                       /calm: without that, where Windows may not use a page file
 *   VCTEST /taken       loads GLSMP.VXD, if it is here, while the cores work
 *   VCTEST /standby     puts the machine to sleep with work on the workers, and
 *                       checks them after somebody has woken it. Also /hibernate
 *   VCTEST /x87         also lets a worker report an x87 error. On an Atom with
 *                       hyperthreading Windows then blames a program on core 0
 *   VCTEST /victim      used by the kill test: starts work and never ends
 *   Add: /other FILE     loads another VxD first, such as GLSMP.VXD
 *        /log FILE      write there and not to the console
 *        /load          use the VELCORE.VXD beside the program if none is installed
 * Exit code: 0 passed, 1 failed, 2 no driver or no workers.
 *
 * Compiled without stack checks (-s): those read FS, which a worker has not got.
 */
#include <windows.h>
#include <ddraw.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "velocitycore/panel.h"
#include "velocitycore/vctestd.h"

static VC_CLIENT *vc;
static VC_INFO info;
static int failures;
static int checks;

#define CHECK(condition) check((condition) != 0, __LINE__, #condition)

static int check(int good, int line, const char *text)
{
    checks++;
    if (!good) {
        failures++;
        printf("  FAIL line %d: %s\n", line, text);
        fflush(stdout);
    }
    return good;
}

static const char *const results[] = { "pending", "done", "fault", "timeout",
                                       "lost", "unsupported", "cancelled" };

static void say(const char *what, const VC_JOB *job)
{
    printf("  %-26s %s", what, results[job->result % 7]);
    if (job->result == VC_FAULT) {
        printf(", vector %lu error %lX at %08lX address %08lX", job->fault.vector,
               job->fault.error, job->fault.eip, job->fault.address);
    }
    printf(", worker %ld\n", (long)job->worker);
    fflush(stdout);
}

static void prepare(VC_JOB *job, VC_FUNCTION fn, void *arg)
{
    memset(job, 0, sizeof *job);
    job->fn = fn;
    job->arg = arg;
}

/* ---- work that can be compared ---- */

#define WORDS 4096
struct work {
    vc_u32 seed;
    vc_u32 sum;
    double real;
    vc_u32 data[WORDS];
};

/* Fills memory, sums it, and does floating point that shows any difference in
 * the control word or precision. */
static void __cdecl do_work(void *arg)
{
    struct work *w = (struct work *)arg;
    vc_u32 value = w->seed;
    vc_u32 sum = 0;
    double real = 1.0;
    int i;

    for (i = 0; i < WORDS; i++) {
        value = value * 1664525ul + 1013904223ul;
        w->data[i] = value;
    }
    for (i = 0; i < WORDS; i++) {
        sum = ((sum << 5) | (sum >> 27)) ^ w->data[i];
        real = real * 1.0000001 + (double)(long)w->data[i] / 3.0;
        if (real > 1e12 || real < -1e12) {
            real /= 1e7;
        }
    }
    w->sum = sum;
    w->real = real;
}

static void test_basic(void)
{
    struct work *shared = (struct work *)vcAlloc(vc, sizeof(struct work) * 16);
    static struct work mine;
    VC_JOB job[16];
    vc_u32 used = 0;
    int round;
    int i;

    if (!CHECK(shared != NULL)) {
        return;
    }
    for (round = 0; round < 50; round++) {
        for (i = 0; i < 16; i++) {
            shared[i].seed = round * 100 + i;
            prepare(&job[i], do_work, &shared[i]);
            CHECK(vcSubmit(vc, &job[i]) == VC_PENDING);
        }
        for (i = 0; i < 16; i++) {
            if (!CHECK(vcWait(vc, &job[i], 5000) == VC_DONE)) {
                say("job", &job[i]);
                return;
            }
            used |= 1ul << job[i].worker;
            mine.seed = round * 100 + i;
            do_work(&mine);
            CHECK(mine.sum == shared[i].sum);
            CHECK(memcmp(&mine.real, &shared[i].real, sizeof mine.real) == 0);
        }
    }
    printf("  800 jobs equal to core 0. Workers used: %lX of %lu\n", used, info.workers);
    CHECK(used == (1ul << info.workers) - 1);
    CHECK(vcFree(vc, shared));
}

/* ---- registers ---- */

struct registers {
    vc_u32 flags, cs, fs, gs, esp, x87, mxcsr, tag;
    vc_u32 xmm[4];
};
extern void read_registers(struct registers *r);
#pragma aux read_registers = ".686" ".xmm" \
    "pushfd" "pop [esi]" "xor eax, eax" "mov ax, cs" "mov [esi+4], eax" \
    "mov ax, fs" "mov [esi+8], eax" "mov ax, gs" "mov [esi+12], eax" \
    "fnstcw word ptr [esi+20]" \
    parm [esi] modify [eax];
extern void read_sse(vc_u32 *mxcsr, vc_u32 *xmm);
#pragma aux read_sse = ".686" ".xmm" "stmxcsr [esi]" "movups [edi], xmm3" \
    parm [esi] [edi];
extern void dirty_sse(const vc_u32 *from);
#pragma aux dirty_sse = ".686" ".xmm" "movups xmm3, [esi]" "movups xmm7, [esi]" \
    parm [esi];
extern void set_x87(vc_u32 *control);
#pragma aux set_x87 = "fldcw word ptr [esi]" parm [esi];

static struct registers seen;
static vc_u32 dirt[4] = { 1, 2, 3, 4 };

static void __cdecl look(void *arg)
{
    struct registers *r = (struct registers *)arg;

    r->x87 = 0;
    r->esp = (vc_u32)&arg;
    read_registers(r);
}

static void __cdecl look_sse(void *arg)
{
    struct registers *r = (struct registers *)arg;

    r->x87 = 0;
    r->esp = (vc_u32)&arg;
    read_registers(r);
    read_sse(&r->mxcsr, r->xmm);
    dirty_sse(dirt);
}

static void test_registers(void)
{
    VC_JOB job;
    vc_u32 control = 0x007F; /* single precision, as Direct3D programs set */
    vc_u32 usual = 0x127F;
    int i;

    for (i = 0; i < 5; i++) {
        if (i == 4) {
            control = 0x0260; /* a program that has x87 errors reported */
        }
        prepare(&job, look_sse, &seen);
        job.needs = VC_NEED_SSE2;
        job.fn_plain = look;
        set_x87(&control);
        vcSubmit(vc, &job);
        set_x87(&usual);
        if (!CHECK(vcWait(vc, &job, 1000) == VC_DONE)) {
            say("registers", &job);
            return;
        }
        CHECK((seen.cs & 3) == 3);
        CHECK(seen.fs == 0 && seen.gs == 0);
        CHECK((seen.flags & 0x3600ul) == 0);  /* interrupts off, no port access */
        CHECK((seen.esp & 31) == 0);          /* where its argument is */
        /* errors are always masked, see velcore.h */
        CHECK((seen.x87 & 0x0F3Ful) == ((control | 0x3Ful) & 0x0F3Ful));
        if (info.worker[0].features & VC_NEED_SSE2) {
            CHECK(seen.mxcsr == 0x1F80ul);
            CHECK(!(seen.xmm[0] | seen.xmm[1] | seen.xmm[2] | seen.xmm[3]));
        }
    }
    printf("  ring %lu, flags %08lX, stack %08lX, x87 %04lX, SSE2 %s\n", seen.cs & 3,
           seen.flags, seen.esp, seen.x87,
           info.worker[0].features & VC_NEED_SSE2 ? "used" : "not on this processor");
}

/* ---- faults ---- */

static void __cdecl bad_null(void *arg) { *(volatile int *)arg = 1; }
static void __cdecl bad_kernel32(void *arg) { *(DWORD *)arg = GetTickCount(); }
static void __cdecl bad_user32(void *arg) { *(int *)arg = GetSystemMetrics(0); }
static void __cdecl bad_gdi32(void *arg) { *(HGDIOBJ *)arg = GetStockObject(0); }
static void __cdecl bad_sleep(void *arg) { Sleep((DWORD)arg); }
static void __cdecl bad_loop(void *arg) { while (*(volatile int *)arg == 0) { } }
extern void do_cli(void);
#pragma aux do_cli = "cli";
extern void do_port(void);
#pragma aux do_port = "in al, 60h" modify [eax];
extern void do_int21(void);
#pragma aux do_int21 = "mov ah, 30h" "int 21h" modify [eax ebx ecx edx];
extern void do_int3(void);
#pragma aux do_int3 = 0xCC;
extern void do_ud2(void);
#pragma aux do_ud2 = 0x0F 0x0B;
extern void do_x87_fault(vc_u32 *control);
#pragma aux do_x87_fault = "fldcw word ptr [esi]" "fldz" "fld1" "fdivrp st(1), st" "fwait" parm [esi];
static void __cdecl bad_cli(void *arg) { arg = arg; do_cli(); }
static void __cdecl bad_port(void *arg) { arg = arg; do_port(); }
static void __cdecl bad_int21(void *arg) { arg = arg; do_int21(); }
static void __cdecl bad_int3(void *arg) { arg = arg; do_int3(); }
static void __cdecl bad_opcode(void *arg) { arg = arg; do_ud2(); }
static void __cdecl bad_divide(void *arg) { *(int *)arg = 5 / *(int *)arg; }
static void __cdecl bad_x87(void *arg) { do_x87_fault((vc_u32 *)arg); }
static int recurse(volatile int *n)
{
    volatile char space[512];

    space[0] = (char)*n;
    return recurse(n) + space[0];
}
static void __cdecl bad_stack(void *arg) { recurse((volatile int *)arg); }

extern void spoil_segments(void);
#pragma aux spoil_segments = "xor eax, eax" "mov es, ax" "mov ax, ds" "mov fs, ax" \
    "mov gs, ax" modify [eax];
static void __cdecl bad_segments(void *arg)
{
    spoil_segments();
    bad_loop(arg);
}

static int zero;
static int target;
static vc_u32 x87_open = 0x1260; /* every x87 exception is reported */

static int x87_errors;

static void test_faults(void)
{
    HANDLE kernel = GetModuleHandle("KERNEL32");
    static const struct {
        const char *name;
        VC_FUNCTION fn;
        void *arg;
        vc_u32 vector;
    } bad[] = {
        { "null pointer", bad_null, 0, 14 },
        { "Windows' memory", bad_null, (void *)0xC0001000ul, 14 },
        { "unregistered address", bad_null, (void *)0x7FFE0000ul, 14 },
        { "call to KERNEL32", bad_kernel32, &target, 14 },
        { "call to USER32", bad_user32, &target, 14 },
        { "call to GDI32", bad_gdi32, &target, 14 },
        { "call to Sleep", bad_sleep, 0, 14 },
        { "int 21h", bad_int21, 0, 13 },
        { "int 3", bad_int3, 0, 13 },
        { "cli", bad_cli, 0, 13 },
        { "port read", bad_port, 0, 13 },
        { "unknown instruction", bad_opcode, 0, 6 },
        { "divide by zero", bad_divide, &zero, 0 },
        { "stack overflow", bad_stack, &zero, 14 },
        { "x87 divide by zero", bad_x87, &x87_open, 16 } /* last: only with /x87 */
    };
    static struct work mine;
    static struct work theirs;
    VC_JOB job;
    int i;

    printf("  KERNEL32 is at %08lX\n", (DWORD)kernel);
    for (i = 0; i < (int)(sizeof bad / sizeof bad[0]) - !x87_errors; i++) {
        zero = 0;
        prepare(&job, bad[i].fn, bad[i].arg);
        vcSubmit(vc, &job);
        vcWait(vc, &job, 3000);
        say(bad[i].name, &job);
        CHECK(job.result == VC_FAULT && job.fault.vector == bad[i].vector);
        if (i >= 3 && i <= 6) {
            CHECK(job.fault.address == job.fault.eip && job.fault.eip >= 0x70000000ul);
        }
        if (job.result == VC_PENDING) {
            vcCancel(vc, &job);
        }
        /* the workers must be as good as before */
        theirs.seed = mine.seed = i;
        prepare(&job, do_work, &theirs);
        vcSubmit(vc, &job);
        CHECK(vcWait(vc, &job, 3000) == VC_DONE);
        do_work(&mine);
        CHECK(mine.sum == theirs.sum && mine.real == theirs.real);
    }
    prepare(&job, bad_loop, &zero);
    job.limit_ms = 200;
    {
        DWORD began = GetTickCount();

        vcSubmit(vc, &job);
        vcWait(vc, &job, 5000);
        began = GetTickCount() - began;
        say("endless loop", &job);
        printf("  ended after %lu ms, limit 200\n", began);
        CHECK(job.result == VC_TIMEOUT && began >= 180 && began < 1000);
    }
    prepare(&job, bad_loop, &zero);
    vcSubmit(vc, &job);
    Sleep(50);
    CHECK(vcWait(vc, &job, 0) == VC_PENDING);
    CHECK(vcCancel(vc, &job) == VC_CANCELLED);
    /* Segment registers left bad by a job that is then ended must not reach the
     * driver's code or the next job. Many jobs wait, so the queue is moved. */
    {
        static struct work many[12];
        VC_JOB rest[12];
        VC_JOB ugly[VC_INFO_WORKERS];
        int round;

        for (round = 0; round < 5; round++) {
            for (i = 0; i < (int)info.workers; i++) {
                prepare(&ugly[i], bad_segments, &zero);
                ugly[i].limit_ms = 60;
                vcSubmit(vc, &ugly[i]);
            }
            for (i = 0; i < 12; i++) {
                many[i].seed = i;
                prepare(&rest[i], do_work, &many[i]);
                CHECK(vcSubmit(vc, &rest[i]) == VC_PENDING);
            }
            for (i = 0; i < (int)info.workers; i++) {
                CHECK(vcWait(vc, &ugly[i], 3000) == VC_TIMEOUT);
            }
            for (i = 0; i < 12; i++) {
                CHECK(vcWait(vc, &rest[i], 3000) == VC_DONE);
                mine.seed = i;
                do_work(&mine);
                CHECK(mine.sum == many[i].sum);
            }
        }
        i = (int)info.workers;
        vcGetInfo(vc, &info);
        CHECK(i == (int)info.workers);
    }
    CHECK(info.workers > 0);
    for (i = 0; i < (int)info.workers; i++) {
        printf("  worker %d: %lu jobs, %lu faults\n", i, info.worker[i].jobs,
               info.worker[i].faults);
    }
}

/* ---- needs ---- */

static void __cdecl mark_one(void *arg) { *(volatile int *)arg = 1; }
static void __cdecl mark_two(void *arg) { *(volatile int *)arg = 2; }

static void test_needs(void)
{
    VC_JOB job;

    target = 0;
    prepare(&job, mark_one, &target);
    job.needs = VC_NEED_AVX; /* no worker offers it */
    CHECK(vcSubmit(vc, &job) == VC_UNSUPPORTED && target == 0);
    job.fn_plain = mark_two;
    CHECK(vcSubmit(vc, &job) == VC_PENDING && vcWait(vc, &job, 1000) == VC_DONE);
    CHECK(target == 2 && job.worker != 0xFFFFFFFFul);
    target = 0;
    job.needs = VC_NEED_SSE2;
    vcSubmit(vc, &job);
    CHECK(vcWait(vc, &job, 1000) == VC_DONE);
    CHECK(target == (info.worker[0].features & VC_NEED_SSE2 ? 1 : 2));
    printf("  core 0 features %lX, worker features %lX, plain version used: %s\n",
           info.core0_features, info.worker[0].features, target == 2 ? "yes" : "no");
}

/* ---- core threads ---- */

#define RING 64
struct ring {
    volatile vc_u32 head;
    volatile vc_u32 tail;
    volatile vc_u32 sum;
    volatile vc_u32 ended;
    volatile vc_u32 lock;
    volatile vc_u32 guarded;
    vc_u32 item[RING];
};

static void __cdecl consumer(VC_THREAD *self, void *arg)
{
    struct ring *r = (struct ring *)arg;

    while (vcThreadWait(self)) {
        while (r->tail != r->head) {
            r->sum += r->item[r->tail % RING];
            r->tail++;
        }
    }
    r->ended = 1;
}

static void __cdecl deaf(VC_THREAD *self, void *arg)
{
    self = self;
    for (;;) {
        (*(volatile vc_u32 *)arg)++;
    }
}

static void __cdecl locker(VC_THREAD *self, void *arg)
{
    struct ring *r = (struct ring *)arg;
    vc_u32 i;

    self = self;
    for (i = 0; i < 100000ul; i++) {
        vcLock(&r->lock);
        r->guarded++;
        vcUnlock(&r->lock);
    }
}

static void __cdecl square(void *arg, vc_u32 index)
{
    ((vc_u32 *)arg)[index] = index * index;
}

static int wait_for(volatile vc_u32 *value, vc_u32 wanted, DWORD ms)
{
    DWORD began = GetTickCount();

    while (*value != wanted) {
        if (GetTickCount() - began > ms) {
            return 0;
        }
        Sleep(0);
    }
    return 1;
}

static void test_threads(int local)
{
    struct ring *r = (struct ring *)vcAlloc(vc, sizeof(struct ring));
    VC_THREAD *thread;
    VC_THREAD *extra[VC_INFO_WORKERS];
    VC_JOB job;
    vc_u32 expect = 0;
    vc_u32 i;
    vc_u32 n = 0;

    if (!CHECK(r != NULL)) {
        return;
    }
    memset(r, 0, sizeof *r);
    thread = vcThreadStart(vc, consumer, r, 0);
    if (!CHECK(thread != NULL)) {
        return;
    }
    CHECK(vcThreadOnWorker(thread) == !local);
    for (i = 1; i <= 20000; i++) {
        while (r->head - r->tail >= RING) {
            Sleep(0);
        }
        r->item[r->head % RING] = i;
        r->head++;
        expect += i;
        vcThreadSignal(thread);
        if (i % 1000 == 0) {
            Sleep(i % 5000 ? 1 : 30); /* so that it goes to sleep as well */
        }
    }
    CHECK(wait_for(&r->tail, r->head, 3000));
    /* vcWaitFor: already there, after each piece, and never */
    CHECK(vcWaitFor(vc, &r->tail, r->head, 0));
    for (i = 1; i <= 1000; i++) {
        r->item[r->head % RING] = i;
        r->head++;
        expect += i;
        vcThreadSignal(thread);
        if (!CHECK(vcWaitFor(vc, &r->tail, r->head, 2000))) {
            break;
        }
    }
    {
        DWORD began = GetTickCount();

        CHECK(!vcWaitFor(vc, &r->ended, 1, 100));
        began = GetTickCount() - began;
        CHECK(began >= 50 && began < 1000);
        printf("  vcWaitFor: 1000 pieces, and gave up after %lu ms of 100 (driver %s MWAIT;"
               " used only where a worker is core 0's hyperthread)\n", began,
               vcHas(vc, VC_FEATURE_WAIT_FOR) ? "offers" : "does not offer");
    }
    if (!local) {
        /* vcThreadSpin: looking for a second must still let memory be taken
         * away and the thread stop; 0 must still see every signal. */
        void *spare = VirtualAlloc(NULL, 4096, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
        vc_u32 spin;
        DWORD began;
        DWORD took;

        for (spin = 0; spin < 3; spin++) {
            vcThreadSpin(thread, spin == 0 ? 1000000ul : spin == 1 ? 0 : VC_SPIN_DEFAULT);
            for (i = 1; i <= 200; i++) {
                r->item[r->head % RING] = i;
                r->head++;
                expect += i;
                vcThreadSignal(thread);
                if (i % 50 == 0) {
                    Sleep(1);
                }
                if (!CHECK(vcWaitFor(vc, &r->tail, r->head, 2000))) {
                    break;
                }
            }
        }
        vcThreadSpin(thread, 1000000ul);
        began = GetTickCount();
        if (CHECK(spare != NULL)) {
            *(volatile vc_u32 *)spare = 1;
            CHECK(vcRegister(vc, spare, 4096));
            CHECK(vcUnregister(vc, spare));
            VirtualFree(spare, 0, MEM_RELEASE);
        }
        took = GetTickCount() - began;
        CHECK(took < 500);
        printf("  vcThreadSpin: 600 pieces at 1 s, 0 and the default; memory taken away "
               "from a looking thread in %lu ms\n", took);
    }
    CHECK(r->sum == expect);
    CHECK(vcThreadResult(thread) == VC_PENDING);
    CHECK(vcThreadStop(thread, 2000) == VC_DONE && r->ended);
    printf("  20000 pieces of work through a ring: sum %s\n",
           r->sum == expect ? "right" : "WRONG");
    if (!local) {
        /* one worker must stay for jobs */
        while (n < VC_INFO_WORKERS &&
               (extra[n] = vcThreadStart(vc, consumer, r, 0)) != NULL) {
            n++;
        }
        printf("  %lu core threads at once with %lu workers\n", n, info.workers);
        CHECK(n == (info.workers < 2 ? info.workers : info.workers - 1));
        /* jobs go on: on the free worker, or here if there is none */
        prepare(&job, mark_one, &target);
        vcSubmit(vc, &job);
        CHECK(vcWait(vc, &job, 1000) == VC_DONE);
        CHECK((job.worker == 0xFFFFFFFFul) == (info.workers == 1));
        {
            static vc_u32 out[1000];
            DWORD began = GetTickCount();

            CHECK(vcParallelFor(vc, square, out, 1000, 0, 0) == VC_DONE);
            CHECK(out[999] == 999ul * 999ul && GetTickCount() - began < 2000);
        }
        while (n) {
            CHECK(vcThreadStop(extra[--n], 2000) == VC_DONE);
        }
        r->sum = 0;
        thread = vcThreadStart(vc, deaf, (void *)&r->sum, 0);
        if (CHECK(thread != NULL)) {
            Sleep(50);
            CHECK(r->sum != 0);
            CHECK(vcThreadStop(thread, 200) == VC_TIMEOUT);
            i = r->sum;
            Sleep(50);
            CHECK(r->sum == i);
        }
    }
    r->guarded = 0;
    thread = vcThreadStart(vc, locker, r, 0);
    if (CHECK(thread != NULL)) {
        for (i = 0; i < 100000ul; i++) {
            vcLock(&r->lock);
            r->guarded++;
            vcUnlock(&r->lock);
        }
        for (i = 0; i < 3000 && vcThreadResult(thread) == VC_PENDING; i++) {
            Sleep(1);
        }
        CHECK(vcThreadStop(thread, 2000) == VC_DONE && r->guarded == 200000ul);
    }
    CHECK(vcFree(vc, r));
}

/* ---- a client without its module (vcOpenEx) ---- */

static void __cdecl mark_three(void *arg) { *(volatile vc_u32 *)arg = 3; }

/* vcLock too: Open Watcom ends it in code of another library function. */
static void __cdecl counter(VC_THREAD *self, void *arg)
{
    volatile vc_u32 *word = (volatile vc_u32 *)arg;

    while (vcThreadWait(self)) {
        vcLock(&word[1]);
        word[0]++;
        vcUnlock(&word[1]);
    }
}

static void test_module(void)
{
    MEMORY_BASIC_INFORMATION m;
    VC_CLIENT *part;
    VC_CLIENT *whole;
    VC_THREAD *thread;
    VC_JOB job;
    volatile vc_u32 *word;
    DWORD whole_ms;
    DWORD part_ms;
    vc_u32 code_bytes = 0;
    vc_u32 stopped;
    DWORD began;

    CHECK(vcOpenEx(VC_API_VERSION, 2) == NULL); /* an unknown flag */
    began = GetTickCount();
    whole = vcOpen(VC_API_VERSION);
    whole_ms = GetTickCount() - began;
    vcClose(whole);
    began = GetTickCount();
    part = vcOpenEx(VC_API_VERSION, VC_OPEN_NO_MODULE);
    part_ms = GetTickCount() - began;
    if (!CHECK(part != NULL)) {
        return;
    }
    word = (volatile vc_u32 *)vcAlloc(part, 4096);
    if (!CHECK(word != NULL)) {
        vcClose(part);
        return;
    }
    word[0] = 0;
    word[1] = 0;

    /* The program's code and statics are not there... */
    prepare(&job, mark_three, (void *)word);
    CHECK(vcSubmit(part, &job) == VC_PENDING && vcWait(part, &job, 2000) == VC_FAULT);
    CHECK(job.fault.vector == 14 && job.fault.eip == (vc_u32)mark_three && *word == 0);
    say("  code not registered      ", &job);

    /* ...until it registers its code. VirtualQuery gives the region from the
     * page asked about on; from the module's start it covers all the code. Only
     * mark_three's page is not enough: counter ends in another function's code. */
    CHECK(VirtualQuery((void *)mark_three, &m, sizeof m) == sizeof m);
    code_bytes = (vc_u32)m.BaseAddress + m.RegionSize - (vc_u32)m.AllocationBase;
    CHECK(vcRegister(part, m.AllocationBase, code_bytes));
    prepare(&job, mark_three, (void *)word);
    CHECK(vcSubmit(part, &job) == VC_PENDING && vcWait(part, &job, 2000) == VC_DONE);
    CHECK(*word == 3);
    prepare(&job, mark_three, &target); /* a static: still not there */
    CHECK(vcSubmit(part, &job) == VC_PENDING && vcWait(part, &job, 2000) == VC_FAULT);
    CHECK(job.fault.vector == 14 && job.fault.address == (vc_u32)&target);
    say("  static not registered    ", &job);

    /* A core thread needs the library's own code, which vcOpenEx registered. */
    thread = vcThreadStart(part, counter, (void *)word, 0);
    if (CHECK(thread != NULL)) {
        CHECK(vcThreadOnWorker(thread));
        vcThreadSignal(thread);
        CHECK(vcWaitFor(part, word, 4, 2000));
        stopped = vcThreadStop(thread, 2000);
        CHECK(stopped == VC_DONE);
        printf("  core thread: %lu after %lu signals, stopped with result %lu\n", *word - 3, 1ul,
               stopped);
    }
    CHECK(vcUnregister(part, m.AllocationBase));
    printf("  vcOpen took %lu ms with the module, vcOpenEx %lu ms without. Code %lu KB\n",
           whole_ms, part_ms, code_bytes / 1024);
    vcClose(part);
}

/* ---- memory ---- */

static void __cdecl add_one(void *arg)
{
    vc_u32 *p = *(vc_u32 **)arg;
    int i;

    for (i = 0; i < 16; i++) {
        p[i]++;
    }
}

static vc_u32 touch(vc_u32 *memory)
{
    static vc_u32 *pointer;
    VC_JOB job;

    pointer = memory;
    prepare(&job, add_one, &pointer);
    vcSubmit(vc, &job);
    return vcWait(vc, &job, 2000);
}

static void test_memory(void)
{
    vc_u32 *heap = (vc_u32 *)VirtualAlloc(NULL, 0x10000, MEM_COMMIT, PAGE_READWRITE);
    vc_u32 *two = heap + 100; /* in the same page */
    vc_u32 *many;
    vc_u32 physical = 0;
    struct ring *r;
    VC_THREAD *thread;
    VC_CLIENT *other;
    HANDLE section;
    int i;

    memset(heap, 0, 0x10000);
    CHECK(touch(heap) == VC_FAULT && heap[0] == 0);
    CHECK(vcRegister(vc, heap, 64) && vcRegister(vc, two, 64));
    CHECK(touch(heap) == VC_DONE && heap[0] == 1 && touch(two) == VC_DONE && two[15] == 1);
    CHECK(vcUnregister(vc, heap));
    CHECK(touch(two) == VC_DONE && two[0] == 2);
    CHECK(!vcUnregister(vc, heap));
    CHECK(vcUnregister(vc, two));
    CHECK(touch(heap) == VC_FAULT && touch(two) == VC_FAULT);

    /* taking memory away from under a core thread, many times */
    r = (struct ring *)vcAlloc(vc, sizeof(struct ring));
    memset(r, 0, sizeof *r);
    thread = vcThreadStart(vc, consumer, r, 0);
    if (CHECK(thread != NULL)) {
        for (i = 0; i < 200; i++) {
            CHECK(vcRegister(vc, heap, 0x10000));
            r->item[r->head % RING] = 1;
            r->head++;
            vcThreadSignal(thread);
            CHECK(vcUnregister(vc, heap));
        }
        CHECK(wait_for(&r->tail, r->head, 2000) && r->sum == 200);
        CHECK(vcThreadStop(thread, 2000) == VC_DONE);
    }
    vcFree(vc, r);

    CHECK(!vcRegister(vc, (void *)GetModuleHandle("KERNEL32"), 0x1000));
    CHECK(!vcRegister(vc, (void *)GetModuleHandle("USER32"), 0x1000));
    CHECK(!vcRegister(vc, (void *)0xC0001000ul, 0x1000));
    CHECK(!vcRegister(vc, (void *)0x1000, 0x1000));
    CHECK(!vcRegister(vc, (void *)0x7FFE0000ul, 0x1000));

    many = (vc_u32 *)vcAllocEx(vc, 0x10000, VC_ALLOC_CONTIGUOUS, &physical);
    CHECK(many != NULL && physical != 0 && (physical & 4095) == 0);
    CHECK(many && touch(many) == VC_DONE && many[0] == 1);
    printf("  64 KB in one piece at %08lX, physical %08lX\n", (DWORD)many, physical);
    /* Up there only a card's memory may be registered. Some PCs have their own
     * memory at addresses like a card's (seen on an i5-4570). */
    CHECK((DWORD)many < 0xC0000000ul || !vcRegister(vc, many, 0x10000));
    CHECK(many && vcFree(vc, many));
    CHECK(touch(many) == VC_FAULT);

    /* memory Windows shares between programs */
    section = CreateFileMapping(INVALID_HANDLE_VALUE, NULL, PAGE_READWRITE, 0, 0x4000, NULL);
    many = (vc_u32 *)MapViewOfFile(section, FILE_MAP_WRITE, 0, 0, 0);
    if (CHECK(many != NULL)) {
        many[0] = 7;
        CHECK(vcRegister(vc, many, 0x4000));
        CHECK(touch(many) == VC_DONE && many[0] == 8);
        CHECK(vcUnregister(vc, many));
        UnmapViewOfFile(many);
    }
    CloseHandle(section);

    /* What a worker writes must reach a file: Windows saves only pages it knows
     * have changed, and these are only read here. */
    {
        HANDLE file = CreateFile("VCTEST.TMP", GENERIC_READ | GENERIC_WRITE, 0, NULL,
                                 CREATE_ALWAYS, 0, NULL);
        vc_u32 old[64];
        DWORD got = 0;
        vc_u32 sum = 0;

        memset(old, 0, sizeof old);
        for (i = 0; i < 256; i++) {
            WriteFile(file, old, sizeof old, &got, NULL);
        }
        FlushFileBuffers(file);
        section = CreateFileMapping(file, NULL, PAGE_READWRITE, 0, 0, NULL);
        many = (vc_u32 *)MapViewOfFile(section, FILE_MAP_WRITE, 0, 0, 0);
        if (CHECK(many != NULL)) {
            for (i = 0; i < 0x4000; i += 1024) {
                sum += ((volatile vc_u32 *)many)[i];
            }
            CHECK(sum == 0 && vcRegister(vc, many, 0x10000));
            CHECK(touch(many + 0x2000) == VC_DONE);
            CHECK(vcUnregister(vc, many));
            UnmapViewOfFile(many);
        }
        CloseHandle(section);
        SetFilePointer(file, 0x8000, NULL, FILE_BEGIN);
        ReadFile(file, old, sizeof old, &got, NULL);
        printf("  written to a mapped file by a worker: %lu, read back %lu\n", 1ul, old[0]);
        CHECK(got == sizeof old && old[0] == 1 && old[15] == 1);
        CloseHandle(file);
        DeleteFile("VCTEST.TMP");
    }

    /* a second client in the same program has its own memory */
    other = vcOpen(VC_API_VERSION);
    if (CHECK(other != NULL)) {
        VC_CLIENT *first = vc;

        CHECK(vcRegister(other, heap, 64));
        CHECK(touch(heap) == VC_FAULT);
        vc = other;
        CHECK(touch(heap) == VC_DONE);
        vc = first;
        vcClose(other);
    }
    for (i = 0; i < 100; i++) { /* nothing may be used up */
        other = vcOpen(VC_API_VERSION);
        if (!CHECK(other != NULL)) {
            break;
        }
        CHECK(vcAlloc(other, 0x20000) != NULL && vcRegister(other, heap, 0x10000));
        vcClose(other);
    }
    CHECK(touch(heap) == VC_FAULT);
    VirtualFree(heap, 0, MEM_RELEASE);
}

/* ---- video memory ---- */

struct band {
    vc_u8 *at;
    vc_u32 pitch;
    vc_u32 bytes; /* in each row */
    vc_u32 rows;
};

static void __cdecl draw_band(void *arg)
{
    const struct band *b = (const struct band *)arg;
    vc_u32 x;
    vc_u32 y;

    for (y = 0; y < b->rows; y++) {
        for (x = 0; x < b->bytes; x++) {
            b->at[y * b->pitch + x] = (vc_u8)(x * 3 + y);
        }
    }
}

/* Draws at the top of the screen from a worker, the way a software renderer
 * would, and reads it back. Found at run time, so old systems still start. */
static void test_video(void)
{
    typedef HRESULT(WINAPI *create_fn)(GUID *, LPDIRECTDRAW *, IUnknown *);
    HMODULE library = LoadLibrary("DDRAW.DLL");
    create_fn create = library ? (create_fn)GetProcAddress(library, "DirectDrawCreate") : NULL;
    static struct band band;
    LPDIRECTDRAW dd = NULL;
    LPDIRECTDRAWSURFACE surface = NULL;
    DDSURFACEDESC d;
    VC_JOB job;
    vc_u32 result = VC_PENDING;
    vc_u32 wrong = 0;
    vc_u32 x;
    vc_u32 y;
    int registered = 0;
    int released = 0;
    HRESULT error = 1;

    memset(&d, 0, sizeof d);
    d.dwSize = sizeof d;
    if (create && (error = create(NULL, &dd, NULL)) == 0 &&
        (error = IDirectDraw_SetCooperativeLevel(dd, NULL, DDSCL_NORMAL)) == 0) {
        d.dwFlags = DDSD_CAPS;
        d.ddsCaps.dwCaps = DDSCAPS_PRIMARYSURFACE;
        error = IDirectDraw_CreateSurface(dd, &d, &surface, NULL);
    }
    memset(&d, 0, sizeof d);
    d.dwSize = sizeof d;
    if (error == 0) {
        error = IDirectDrawSurface_Lock(surface, NULL, &d, DDLOCK_WAIT, NULL);
    }
    if (error) {
        printf("  NOT TESTED: no DirectDraw screen here (error %08lX)\n", error);
        return;
    }
    band.at = (vc_u8 *)d.lpSurface;
    band.pitch = (vc_u32)d.lPitch;
    band.bytes = d.dwWidth * d.ddpfPixelFormat.dwRGBBitCount / 8;
    band.rows = 32;
    registered = vcRegister(vc, d.lpSurface, band.pitch * d.dwHeight);
    if (registered) {
        prepare(&job, draw_band, &band);
        vcSubmit(vc, &job);
        result = vcWait(vc, &job, 5000);
        for (y = 0; y < band.rows; y++) {
            for (x = 0; x < band.bytes; x++) {
                wrong += band.at[y * band.pitch + x] != (vc_u8)(x * 3 + y);
            }
        }
        released = vcUnregister(vc, d.lpSurface);
    }
    IDirectDrawSurface_Unlock(surface, NULL);
    printf("  %lux%lux%lu at %08lX, %lu bytes a row: job %s, %lu bytes wrong\n", d.dwWidth,
           d.dwHeight, d.ddpfPixelFormat.dwRGBBitCount, (DWORD)band.at, band.pitch,
           results[result % 7], wrong);
    CHECK(registered && released && result == VC_DONE && wrong == 0);
    IDirectDrawSurface_Release(surface);
    IDirectDraw_Release(dd);
    InvalidateRect(NULL, NULL, TRUE);
}

/* ---- loops ---- */

extern vc_u32 fs_now(void);
#pragma aux fs_now = "xor eax, eax" "mov ax, fs" value [eax];
static void __cdecl square_badly(void *arg, vc_u32 index)
{
    if (fs_now() == 0) { /* on a worker only */
        arg = NULL;
    } else if (index < 2) {
        Sleep(20); /* so that a worker gets a share */
    }
    ((vc_u32 *)arg)[index] = index * index;
}

static void test_parallel(void)
{
    static vc_u32 out[10000];
    vc_u32 i;
    vc_u32 wrong = 0;

    CHECK(vcParallelFor(vc, square, out, 10000, 0, 0) == VC_DONE);
    for (i = 0; i < 10000; i++) {
        wrong += out[i] != i * i;
    }
    CHECK(wrong == 0);
    CHECK(vcParallelFor(vc, square, out, 1, 0, 0) == VC_DONE);
    CHECK(vcParallelFor(vc, square, out, 0, 0, 0) == VC_DONE);
    memset(out, 0, sizeof out);
    CHECK(vcParallelFor(vc, square, out, 10000, VC_NEED_AVX, square) == VC_DONE);
    CHECK(out[9999] == 9999ul * 9999ul);
    CHECK(vcParallelFor(vc, square_badly, out, 10000, 0, 0) == VC_FAULT);
    printf("  loops of 10000, 1 and 0 steps: %lu wrong\n", wrong);
}

/* ---- another program dies ---- */

static void __cdecl victim_thread(VC_THREAD *self, void *arg)
{
    while (vcThreadWait(self)) {
        (*(volatile vc_u32 *)arg)++;
    }
}

static int victim(void)
{
    static VC_JOB job[20];
    static vc_u32 count;
    /* With one worker, jobs must hold it: past a core thread, other programs' jobs
     * would not wait but run on core 0. */
    VC_THREAD *thread = info.workers > 1 ? vcThreadStart(vc, victim_thread, &count, 0) : NULL;
    int i;

    if (thread) {
        vcThreadSignal(thread);
    }
    vcAlloc(vc, 0x100000);
    for (i = 0; i < 20; i++) {
        prepare(&job[i], bad_loop, &zero);
        job[i].limit_ms = 600000ul;
        vcSubmit(vc, &job[i]);
    }
    printf("victim ready\n");
    fflush(stdout);
    Sleep(60000);
    return 0;
}

static char program[MAX_PATH];
static int use_load;

static void test_kill(void)
{
    static struct work mine;
    static struct work theirs;
    STARTUPINFO startup;
    PROCESS_INFORMATION process;
    char command[MAX_PATH + 32];
    VC_JOB job;
    int round;
    DWORD began;
    DWORD worst = 0;

    for (round = 0; round < 10; round++) {
        memset(&startup, 0, sizeof startup);
        startup.cb = sizeof startup;
        sprintf(command, "\"%s\" /victim%s", program, use_load ? " /load" : "");
        if (!CHECK(CreateProcess(NULL, command, NULL, NULL, FALSE, 0, NULL, NULL,
                                 &startup, &process))) {
            return;
        }
        Sleep(1500); /* it now holds every worker */
        theirs.seed = mine.seed = round;
        prepare(&job, do_work, &theirs);
        CHECK(vcSubmit(vc, &job) == VC_PENDING);
        CHECK(vcWait(vc, &job, 100) == VC_PENDING);
        began = GetTickCount();
        TerminateProcess(process.hProcess, 1);
        CHECK(vcWait(vc, &job, 5000) == VC_DONE);
        began = GetTickCount() - began;
        worst = began > worst ? began : worst;
        do_work(&mine);
        CHECK(mine.sum == theirs.sum);
        CloseHandle(process.hThread);
        CloseHandle(process.hProcess);
    }
    vcGetInfo(vc, &info);
    printf("  10 programs ended while holding every worker. Workers now: %lu. Our job "
           "then finished within %lu ms\n", info.workers, worst);
    CHECK(info.workers > 0);
}

/* Loads a VxD that is beside this program. By full path, because Windows
 * otherwise takes an older one it finds in its SYSTEM folder. */
static HANDLE load_vxd(const char *name)
{
    char path[MAX_PATH + 24] = "\\\\.\\";

    GetModuleFileName(NULL, path + 4, MAX_PATH);
    strcpy(strrchr(path, '\\') + 1, name);
    return CreateFile(path, 0, 0, NULL, 0, FILE_FLAG_DELETE_ON_CLOSE, NULL);
}

/* ---- a VxD as a client ---- */

static void test_vxd(void)
{
    HANDLE device = load_vxd("VCTESTD.VXD");
    struct vctestd_result r;
    DWORD got = 0;
    int i;

    if (!CHECK(device != INVALID_HANDLE_VALUE)) {
        printf("  VCTESTD.VXD did not load (error %lu)\n", GetLastError());
        return;
    }
    memset(&r, 0, sizeof r);
    CHECK(DeviceIoControl(device, VCTESTD_START, NULL, 0, NULL, 0, &got, NULL));
    for (i = 0; i < 300; i++) {
        Sleep(10);
        if (!DeviceIoControl(device, VCTESTD_RESULT, NULL, 0, &r, sizeof r, &got, NULL)) {
            break;
        }
        if (r.finished) {
            break;
        }
    }
    printf("  step %lu, error %lu, %lu of %lu callbacks, buffer %08lX physical %08lX "
           "(page table says %08lX)\n", r.step, r.error, r.callbacks, r.jobs, r.buffer,
           r.physical, r.page_entry & 0xFFFFF000ul);
    printf("  callback after the job ended: average %lu us, longest %lu us\n",
           r.callbacks ? r.delay_total_us / r.callbacks : 0, r.delay_longest_us);
    printf("  fault in ring 0: result %lu vector %lu; stack overflow: result %lu vector "
           "%lu at %08lX address %08lX error %lX; endless: result %lu\n", r.fault_result,
           r.fault_vector, r.stack_result, r.stack_vector, r.stack_eip, r.stack_address,
           r.stack_error, r.loop_result);
    CHECK(r.finished && r.error == 0 && r.callbacks == r.jobs && r.wrong == 0);
    CHECK(r.ring == 0 && r.on_core0 == r.callbacks);
    CHECK(r.physical && r.physical == (r.page_entry & 0xFFFFF000ul));
    CHECK(r.fault_result == VC_FAULT && r.fault_vector == 14);
    CHECK(r.stack_result == VC_FAULT && r.stack_vector == 8);
    CHECK(r.loop_result == VC_TIMEOUT);
    CloseHandle(device);
    vcGetInfo(vc, &info);
    CHECK(info.workers > 0);
}

/* ---- the interface, as older and newer programs would use it ---- */

static void __cdecl unknown_call(void *arg);
extern vc_u32 call_worker(vc_u32 number);
#pragma aux call_worker = "int 3Eh" parm [eax] value [eax];
static void __cdecl unknown_call(void *arg)
{
    *(vc_u32 *)arg = call_worker(77);
}

static DWORD raw(HANDLE h, DWORD code, void *in, DWORD in_bytes, void *out, DWORD out_bytes,
                 DWORD *got)
{
    *got = 0;
    return DeviceIoControl(h, code, in, in_bytes, out, out_bytes, got, NULL) ? 0
                                                                             : GetLastError();
}

/* Talks to the driver with the sizes and numbers of version 1 written out, so
 * this goes on testing them when the headers change. */
static void test_interface(void)
{
    HANDLE h = CreateFile("\\\\.\\VELCORE", 0, 0, NULL, 0, 0, NULL);
    vc_u32 version = 0x00020000ul; /* a version 2 program */
    vc_u32 reply[64];
    vc_u32 block[300];
    vc_u32 submit[20];
    vc_u32 in[2];
    vc_u32 answer = 99;
    vc_u32 *slot;
    vc_u32 *memory;
    DWORD got;
    VC_JOB job;
    int i;

    if (!CHECK(h != INVALID_HANDLE_VALUE)) {
        return;
    }
    CHECK(raw(h, 32, &version, 4, reply, 64, &got) != 0);
    version = 0x00010063ul; /* 1.99 */
    CHECK(raw(h, 32, &version, 4, reply, 60, &got) != 0); /* less than any version had */
    memset(reply, 0x55, sizeof reply);
    CHECK(raw(h, 32, &version, 4, reply, 64, &got) == 0 && got == 64 && reply[0] == 64);
    CHECK(reply[1] >> 16 == 1 && reply[16] == 0x55555555ul);
    CHECK(reply[3] >= 32 && reply[4] >= 64 && reply[6] >= 2048 && reply[9] >= 32768);
    memset(block, 0x55, sizeof block);
    CHECK(raw(h, 33, NULL, 0, block, 544, &got) == 0 && got == 544 && block[0] == 544);
    CHECK(block[136] == 0x55555555ul && block[2] == info.workers);
    CHECK(raw(h, 33, NULL, 0, block, 540, &got) != 0);
    CHECK(raw(h, 33, NULL, 0, block, sizeof block, &got) == 0 && got == block[0]);

    in[0] = 4096;
    in[1] = 0;
    CHECK(raw(h, 34, in, 8, reply + 20, 8, &got) == 0);
    memory = (vc_u32 *)reply[20];
    memset(memory, 0x90, 64);
    ((vc_u8 *)memory)[0] = 0xC3; /* a job that only returns */
    slot = (vc_u32 *)reply[2];
    for (i = 0; i < 5; i++) {
        static const struct {
            vc_u32 bytes, extra, flags, refused;
        } kind[5] = {
            { 44, 0, 0, 0 },      /* version 1 */
            { 64, 0, 0, 0 },      /* longer, and the rest is zero */
            { 64, 7, 0, 1 },      /* longer, and it asks for something unknown */
            { 40, 0, 0, 1 },      /* too short */
            { 44, 0, 0x100, 2 }   /* a flag from the future */
        };
        DWORD error;

        memset(submit, 0, sizeof submit);
        submit[0] = kind[i].bytes;
        submit[1] = 0;
        submit[2] = kind[i].flags;
        submit[3] = (vc_u32)memory;
        submit[7] = 0x37F;
        submit[8] = 0x1F80;
        submit[12] = kind[i].extra;
        slot[0] = 1; /* claimed */
        answer = 99;
        error = raw(h, 38, submit, kind[i].bytes, &answer, 4, &got);
        if (kind[i].refused == 1) {
            CHECK(error != 0);
        } else if (kind[i].refused == 2) {
            CHECK(error == 0 && answer == 5);
        } else if (CHECK(error == 0 && answer == 0)) {
            CHECK(wait_for(&slot[0], 4, 2000) && slot[1] == 1);
        }
        slot[0] = 0;
    }
    CHECK(raw(h, 63, in, 8, reply, 64, &got) != 0); /* a request from the future */
    CloseHandle(h);

    target = 0;
    prepare(&job, unknown_call, &target);
    vcSubmit(vc, &job);
    CHECK(vcWait(vc, &job, 1000) == VC_DONE && target == -1);
    CHECK(!vcHas(vc, 0x80000000ul));
    printf("  version 1 sizes, longer and shorter ones, unknown flags and calls\n");
}

/* ---- memory types ---- */

/*
 * Write-combined memory, typed through the PAT as a display driver does, then
 * registered. VCTESTD times a 64 KB write on core 0 and on a worker. Only where
 * the machine shows the types in its times (not QEMU) are the times checked.
 */
static void test_write_combining(HANDLE device)
{
    struct vctestd_wc wc;
    DWORD got = 0;
    int differs;

    memset(&wc, 0, sizeof wc);
    if (!CHECK(DeviceIoControl(device, VCTESTD_WC, NULL, 0, &wc, sizeof wc, &got, NULL))) {
        return;
    }
    if (wc.error == 1) {
        printf("  write-combining: this processor has no PAT\n");
        return;
    }
    CHECK(wc.error == 0);
    printf("  64 KB written, cycles. Core 0: WB %lu, UC %lu, WC %lu. Worker: WB %lu, "
           "typed WC before vcMemoryTypesChanged %lu (PAT high %08lX), after %lu (%08lX). "
           "Page entry %08lX, %lu words seen. Error %lu\n",
           wc.core0_wb, wc.core0_uc, wc.core0_wc, wc.worker_wb, wc.worker_before,
           wc.worker_pat_before, wc.worker_after, wc.worker_pat_after, wc.page_entry,
           wc.seen_on_core0, wc.error);
    if (wc.error) {
        return;
    }
    CHECK((wc.page_entry & 0x98ul) == 0x98ul);
    CHECK(wc.worker_pat_after >> 24 == 1);
    CHECK(wc.worker_pat_before >> 24 == wc.pat[1] >> 24);
    CHECK(wc.seen_on_core0 == 16384ul);
    differs = wc.core0_uc > 4 * wc.core0_wc;
    printf("  the times %s the memory type\n", differs ? "show" : "do not show");
    if (differs) {
        CHECK(wc.worker_before > 4 * wc.worker_after); /* UC on the worker until then */
        CHECK(wc.worker_after < 2 * wc.core0_wc);       /* then WC, as on core 0 */
    }
}

static void test_types(void)
{
    HANDLE device = load_vxd("VCTESTD.VXD");
    struct ring *r = (struct ring *)vcAlloc(vc, sizeof(struct ring));
    VC_THREAD *thread = vcThreadStart(vc, consumer, r, 0);
    vc_u32 pat[3][4];
    vc_u32 on = 1;
    DWORD got;
    DWORD began = GetTickCount();
    int i;

    if (!CHECK(device != INVALID_HANDLE_VALUE && r && thread)) {
        return;
    }
    memset(r, 0, sizeof *r);
    if (!vcThreadOnWorker(thread) || info.workers == 1) { /* the reader needs a worker */
        vcThreadStop(thread, 2000);
        thread = NULL;
    }
    CHECK(vcHas(vc, VC_FEATURE_MEMORY_TYPES));
    memset(pat, 0, sizeof pat);
    DeviceIoControl(device, VCTESTD_READ_PAT, NULL, 0, pat[0], 16, &got, NULL);
    for (i = 0; i < 20; i++) {
        on = 1;
        DeviceIoControl(device, VCTESTD_PAT, &on, 4, NULL, 0, &got, NULL);
        CHECK(vcMemoryTypesChanged(vc));
        DeviceIoControl(device, VCTESTD_READ_PAT, NULL, 0, pat[1], 16, &got, NULL);
        on = 0;
        DeviceIoControl(device, VCTESTD_PAT, &on, 4, NULL, 0, &got, NULL);
        CHECK(vcMemoryTypesChanged(vc));
        DeviceIoControl(device, VCTESTD_READ_PAT, NULL, 0, pat[2], 16, &got, NULL);
        CHECK(pat[1][1] != pat[0][1]); /* it was changed on core 0 */
        CHECK(pat[1][0] == pat[1][2] && pat[1][1] == pat[1][3]);
        CHECK(pat[2][0] == pat[2][2] && pat[2][1] == pat[2][3] && pat[2][1] == pat[0][1]);
        if (thread) {
            r->item[r->head % RING] = 1;
            r->head++;
            vcThreadSignal(thread);
        }
    }
    printf("  PAT %08lX%08lX, changed to %08lX%08lX: worker had %08lX%08lX. 40 changes in "
           "%lu ms\n", pat[0][1], pat[0][0], pat[1][1], pat[1][0], pat[1][3], pat[1][2],
           GetTickCount() - began);
    if (thread) {
        CHECK(wait_for(&r->tail, r->head, 2000));
        CHECK(vcThreadStop(thread, 2000) == VC_DONE);
    }
    vcFree(vc, r);
    test_write_combining(device);
    CloseHandle(device);
}

/* ---- cost of handing work over. Means nothing in a VM. ---- */

static void __cdecl nothing(void *arg) { arg = arg; }
static void __cdecl echo(VC_THREAD *self, void *arg)
{
    volatile vc_u32 *p = (volatile vc_u32 *)arg;

    while (vcThreadWait(self)) {
        p[1] = p[0];
    }
}

static void test_speed(void)
{
    LARGE_INTEGER a;
    LARGE_INTEGER b;
    LARGE_INTEGER f;
    vc_u32 *p = (vc_u32 *)vcAlloc(vc, 4096);
    VC_THREAD *thread;
    VC_JOB job;
    int i;
    int idle;

    QueryPerformanceFrequency(&f);
    for (idle = 0; idle < 2; idle++) {
        double total = 0;
        int rounds = idle ? 50 : 5000;

        for (i = 0; i < rounds; i++) {
            if (idle) {
                Sleep(5);
            }
            QueryPerformanceCounter(&a);
            prepare(&job, nothing, 0);
            vcSubmit(vc, &job);
            while (vcWait(vc, &job, 0) == VC_PENDING) {
            }
            QueryPerformanceCounter(&b);
            total += (double)(b.LowPart - a.LowPart);
        }
        printf("  empty job, worker %s: %.1f us\n", idle ? "asleep" : "awake ",
               total * 1e6 / f.LowPart / rounds);
    }
    p[0] = p[1] = 0;
    thread = vcThreadStart(vc, echo, p, 0);
    for (idle = 0; thread && idle < 2; idle++) {
        double total = 0;
        int rounds = idle ? 50 : 5000;

        for (i = 0; i < rounds; i++) {
            vc_u32 wanted = p[0] + 1;

            if (idle) {
                Sleep(5);
            }
            QueryPerformanceCounter(&a);
            p[0] = wanted;
            vcThreadSignal(thread);
            while (((volatile vc_u32 *)p)[1] != wanted) {
            }
            QueryPerformanceCounter(&b);
            total += (double)(b.LowPart - a.LowPart);
        }
        printf("  core thread, %s: %.1f us\n", idle ? "asleep" : "awake ",
               total * 1e6 / f.LowPart / rounds);
    }
    if (CHECK(thread != NULL)) {
        vcThreadStop(thread, 2000);
    }
    vcFree(vc, p);
}

/* ---- the long one ---- */

/* Another program, which keeps touching more memory than the machine has. */
static int pressure(void)
{
    MEMORYSTATUS status;
    vc_u32 bytes;
    volatile vc_u8 *memory;
    vc_u32 at;

    status.dwLength = sizeof status;
    GlobalMemoryStatus(&status);
    bytes = (vc_u32)status.dwTotalPhys + 32ul * 1024 * 1024;
    memory = (volatile vc_u8 *)VirtualAlloc(NULL, bytes, MEM_RESERVE | MEM_COMMIT,
                                            PAGE_READWRITE);
    if (!memory) {
        return 1;
    }
    for (;;) {
        for (at = 0; at < bytes; at += 4096) {
            memory[at]++;
        }
    }
}

static HANDLE start_pressure(void)
{
    STARTUPINFO startup;
    PROCESS_INFORMATION process;
    char command[MAX_PATH + 32];

    memset(&startup, 0, sizeof startup);
    startup.cb = sizeof startup;
    sprintf(command, "\"%s\" /pressure", program);
    if (!CreateProcess(NULL, command, NULL, NULL, FALSE, 0, NULL, NULL, &startup, &process)) {
        return NULL;
    }
    CloseHandle(process.hThread);
    return process.hProcess;
}

static void test_soak(vc_u32 seconds, int press)
{
    struct work *own = (struct work *)VirtualAlloc(NULL, sizeof(struct work) * 8, MEM_COMMIT,
                                                   PAGE_READWRITE);
    static struct work mine;
    VC_JOB job[8];
    DWORD began = GetTickCount();
    DWORD shown = began;
    HANDLE other = press ? start_pressure() : NULL;
    MEMORYSTATUS status;
    vc_u32 rounds = 0;
    vc_u32 not_taken = 0;
    int i;

    CHECK(vcRegister(vc, own, sizeof(struct work) * 8));
    while (GetTickCount() - began < seconds * 1000ul && failures < 20) {
        for (i = 0; i < 8; i++) {
            own[i].seed = rounds * 8 + i;
            prepare(&job[i], do_work, &own[i]);
            job[i].limit_ms = 60000;
            vcSubmit(vc, &job[i]);
        }
        for (i = 0; i < 8; i++) {
            if (!CHECK(vcWait(vc, &job[i], 60000) == VC_DONE)) {
                say("soak job", &job[i]);
            }
            not_taken += job[i].worker == 0xFFFFFFFFul;
            mine.seed = rounds * 8 + i;
            do_work(&mine);
            CHECK(memcmp(mine.data, own[i].data, sizeof mine.data) == 0);
            CHECK(mine.sum == own[i].sum &&
                  memcmp(&mine.real, &own[i].real, sizeof mine.real) == 0);
        }
        rounds++;
        if (GetTickCount() - shown > 60000) {
            shown = GetTickCount();
            status.dwLength = sizeof status;
            GlobalMemoryStatus(&status);
            printf("  %lu s, %lu jobs, %d failures, %lu KB of memory free, %lu MB in the "
                   "page file\n", (shown - began) / 1000, rounds * 8, failures,
                   (DWORD)status.dwAvailPhys >> 10,
                   (DWORD)(status.dwTotalPageFile - status.dwAvailPageFile) >> 20);
            /* the buffers give up their place and get another */
            CHECK(vcUnregister(vc, own));
            CHECK(vcRegister(vc, own, sizeof(struct work) * 8));
            fflush(stdout);
        }
    }
    if (press && CHECK(other != NULL)) {
        CHECK(WaitForSingleObject(other, 0) == WAIT_TIMEOUT); /* still at it */
        TerminateProcess(other, 0);
        CloseHandle(other);
    }
    printf("  %lu jobs compared in %lu s, %lu not run by a worker\n", rounds * 8,
           (GetTickCount() - began) / 1000, not_taken);
    CHECK(not_taken == 0);
    vcUnregister(vc, own);
}

/* ---- another driver takes the cores ---- */

/* Loads GLSMP.VXD while our cores work. It only has to be loaded: this driver
 * must give the cores up, say so, and go on without. */
static void test_taken(void)
{
    static struct work mine;
    static struct work theirs;
    VC_JOB stuck[VC_INFO_WORKERS + 1];
    VC_THREAD *thread;
    VC_JOB job;
    HANDLE device;
    struct ring *r = (struct ring *)vcAlloc(vc, sizeof(struct ring));
    vc_u32 i;

    memset(r, 0, sizeof *r);
    for (i = 0; i <= info.workers; i++) { /* the last one has to wait */
        prepare(&stuck[i], bad_loop, &zero);
        stuck[i].limit_ms = 600000ul;
        CHECK(vcSubmit(vc, &stuck[i]) == VC_PENDING);
    }
    Sleep(50);
    device = load_vxd("GLSMP.VXD");
    if (device == INVALID_HANDLE_VALUE) {
        printf("  NOT TESTED: GLSMP.VXD is not here (error %lu)\n", GetLastError());
        for (i = 0; i <= info.workers; i++) {
            vcCancel(vc, &stuck[i]);
        }
        return;
    }
    for (i = 0; i <= info.workers; i++) {
        CHECK(vcWait(vc, &stuck[i], 1000) == VC_LOST);
    }
    theirs.seed = mine.seed = 9;
    prepare(&job, do_work, &theirs);
    CHECK(vcSubmit(vc, &job) == VC_DONE && job.worker == 0xFFFFFFFFul);
    do_work(&mine);
    CHECK(mine.sum == theirs.sum);
    vcGetInfo(vc, &info);
    printf("  %lu workers: %s\n", info.workers, vcReason(info.reason));
    CHECK(info.workers == 0);
    thread = vcThreadStart(vc, consumer, r, 0); /* a Windows thread now */
    if (CHECK(thread != NULL)) {
        CHECK(!vcThreadOnWorker(thread));
        CHECK(vcThreadStop(thread, 2000) == VC_DONE);
    }
    CloseHandle(device);
}

/* ---- sleep ---- */

static vc_u32 times_slept(void)
{
    struct vc_status status;
    HANDLE h = CreateFile("\\\\.\\VELCORE", 0, 0, NULL, 0, 0, NULL);
    DWORD got = 0;

    memset(&status, 0, sizeof status);
    DeviceIoControl(h, VC_DIOC_STATUS, NULL, 0, &status, sizeof status, &got, NULL);
    CloseHandle(h);
    return status.suspends;
}

/* Puts the machine to sleep with work on every worker. Somebody wakes it. */
static void test_sleep(int deep)
{
    static struct work mine;
    static struct work theirs;
    struct ring *r = (struct ring *)vcAlloc(vc, sizeof(struct ring));
    vc_u32 before = times_slept();
    vc_u32 workers = info.workers;
    VC_THREAD *thread;
    VC_JOB stuck;
    VC_JOB job;
    BOOL slept;
    DWORD error;

    memset(r, 0, sizeof *r);
    thread = info.workers > 1 ? vcThreadStart(vc, consumer, r, 0) : NULL;
    prepare(&stuck, bad_loop, &zero);
    stuck.limit_ms = 600000ul;
    vcSubmit(vc, &stuck);
    Sleep(100);
    printf("  going to sleep\n");
    fflush(stdout);
    SetLastError(0);
    slept = SetSystemPowerState(!deep, TRUE);
    error = GetLastError();
    Sleep(2000);
    vcGetInfo(vc, &info);
    printf("  awake. Windows says %d (error %lu), the driver was told %lu time(s), %lu workers "
           "(%s)\n", slept, error, times_slept() - before, info.workers, vcReason(info.reason));
    if (times_slept() == before) {
        printf("  NOT TESTED: the machine did not sleep\n");
        vcCancel(vc, &stuck);
        return;
    }
    CHECK(vcWait(vc, &stuck, 1000) == VC_LOST);
    if (thread) {
        CHECK(vcThreadStop(thread, 1000) == VC_LOST);
    }
    CHECK(info.workers == workers);
    theirs.seed = mine.seed = 3;
    prepare(&job, do_work, &theirs);
    vcSubmit(vc, &job);
    CHECK(vcWait(vc, &job, 2000) == VC_DONE && job.worker != 0xFFFFFFFFul);
    do_work(&mine);
    CHECK(mine.sum == theirs.sum);
}

int main(int argc, char **argv)
{
    static const char *const names[] = { "basic", "registers", "faults", "needs",
                                         "threads", "memory", "parallel", "kill",
                                         "vxd", "speed", "video", "interface",
                                         "types", "module" };
    const char *only = NULL;
    vc_u32 soak = 0;
    int is_victim = 0;
    int sleep = 0;
    int taken = 0;
    HANDLE other = INVALID_HANDLE_VALUE;
    int calm = 0;
    int quick = 0;
    DWORD open_error;
    HANDLE loaded = INVALID_HANDLE_VALUE;
    int i;

    for (i = 1; i < argc; i++) {
        if (stricmp(argv[i], "/load") == 0) {
            use_load = 1;
        } else if (stricmp(argv[i], "/victim") == 0) {
            is_victim = 1;
        } else if (stricmp(argv[i], "/pressure") == 0) {
            return pressure();
        } else if (stricmp(argv[i], "/taken") == 0) {
            taken = 1;
        } else if (stricmp(argv[i], "/standby") == 0) {
            sleep = 1;
        } else if (stricmp(argv[i], "/hibernate") == 0) {
            sleep = 2;
        } else if (stricmp(argv[i], "/other") == 0 && i + 1 < argc) {
            /* stays loaded, if it can be loaded this way, until this ends */
            other = load_vxd(argv[++i]);
            printf("%s: %s\n", argv[i], other == INVALID_HANDLE_VALUE ? "did not load"
                                                                       : "loaded");
        } else if (stricmp(argv[i], "/log") == 0 && i + 1 < argc) {
            freopen(argv[++i], "w", stdout);
        } else if (stricmp(argv[i], "/quick") == 0) {
            quick = 1;
        } else if (stricmp(argv[i], "/x87") == 0) {
            x87_errors = 1;
        } else if (stricmp(argv[i], "/calm") == 0) {
            calm = 1;
        } else if (stricmp(argv[i], "/only") == 0 && i + 1 < argc) {
            only = argv[++i];
        } else if (stricmp(argv[i], "/soak") == 0 && i + 1 < argc) {
            soak = strtoul(argv[++i], NULL, 10);
        }
    }
    GetModuleFileName(NULL, program, sizeof program);
    if (use_load) {
        loaded = CreateFile("\\\\.\\VELCORE", 0, 0, NULL, 0, 0, NULL);
        if (loaded != INVALID_HANDLE_VALUE && !is_victim) {
            printf("A driver is loaded already; using that, not the one here.\n");
        }
        if (loaded == INVALID_HANDLE_VALUE) {
            loaded = load_vxd("VELCORE.VXD");
        }
    }
    SetLastError(0);
    vc = vcOpen(VC_API_VERSION);
    open_error = GetLastError();
    if (!vc) {
        printf("vcOpen failed\n");
        return 1;
    }
    memset(&info, 0, sizeof info);
    info.bytes = sizeof info;
    CHECK(vcGetInfo(vc, &info));
    if (is_victim) {
        return victim();
    }
    printf("driver %lX, %lu workers (%s), core 0 features %lX\n", info.driver_version,
           info.workers, vcReason(info.reason), info.core0_features);
    if (!info.driver_version) {
        printf("opening the driver gave error %lu\n", open_error);
    }
    if (!info.workers) { /* the same calls must still work */
        static struct work mine;
        static struct work theirs;
        static vc_u32 out[100];
        VC_JOB job;

        theirs.seed = mine.seed = 5;
        prepare(&job, do_work, &theirs);
        CHECK(vcSubmit(vc, &job) == VC_DONE && vcWait(vc, &job, 0) == VC_DONE);
        do_work(&mine);
        CHECK(mine.sum == theirs.sum);
        CHECK(vcParallelFor(vc, square, out, 100, 0, 0) == VC_DONE && out[99] == 9801);
        test_threads(1);
        vcClose(vc);
        printf("%d checks, %d failed. %s without workers\n", checks, failures,
               failures ? "FAILED" : "PASSED");
        return failures ? 1 : 2;
    }
    if (taken) {
        printf("taken\n");
        test_taken();
        soak = 1; /* nothing else */
    } else if (sleep) {
        printf("sleep\n");
        test_sleep(sleep == 2);
        soak = 1; /* nothing else */
    } else if (soak) {
        printf("soak\n");
        test_soak(soak, !calm);
    }
    for (i = 0; !soak && i < (int)(sizeof names / sizeof names[0]); i++) {
        if (quick && i > 6) {
            break;
        }
        if (only && stricmp(only, names[i]) != 0) {
            continue;
        }
        printf("%s\n", names[i]);
        fflush(stdout);
        switch (i) {
        case 0: test_basic(); break;
        case 1: test_registers(); break;
        case 2: test_faults(); break;
        case 3: test_needs(); break;
        case 4: test_threads(0); break;
        case 5: test_memory(); break;
        case 6: test_parallel(); break;
        case 7: test_kill(); break;
        case 8: test_vxd(); break;
        case 9: test_speed(); break;
        case 10: test_video(); break;
        case 11: test_interface(); break;
        case 12: test_types(); break;
        case 13: test_module(); break;
        }
    }
    vcClose(vc);
    if (other != INVALID_HANDLE_VALUE) {
        CloseHandle(other);
    }
    printf("%d checks, %d failed. %s\n", checks, failures, failures ? "FAILED" : "PASSED");
    if (loaded != INVALID_HANDLE_VALUE) {
        CloseHandle(loaded);
    }
    return failures != 0;
}
