/*
 * VCBENCH.EXE: what waiting for a core thread costs, measured the way
 * Velocity9x hands work to one (its trial of 18 Dec 2026).
 *
 * The caller raises `ready`, calls vcThreadSignal and waits until the worker
 * sets `done`. The worker does a fixed piece of floating point work, about
 * as long as Velocity9x's Gen3 batch build (37,800 cycles on the normal
 * processor of the Atom N280). For each way of waiting it gives, in cycles:
 *   signal  the vcThreadSignal call
 *   start   from raising `ready` to the worker starting the work
 *   work    the work, timed on the worker
 *   trip    from raising `ready` to the caller seeing `done`
 * Each is run with the caller doing nothing between pieces (the worker is still
 * awake) and with 150,000 cycles of the caller's own work between them (the
 * worker has gone to sleep).
 *
 *   VCBENCH [/log FILE] [/pieces N] [/gap CYCLES] [/halt | /fresh] [/share] [/load]
 *   /gap    the caller's work between pieces in the second pair of runs
 *   /spin   vcThreadSpin for the core thread, in microseconds
 *   /halt   restarts the cores sleeping with HLT and not MWAIT, if no other
 *           program uses them, so that vcThreadSignal has to call the driver
 *   /fresh  stops them first, so that they start as usual
 *   /share  measures sharing instead: vcParallelFor with pieces of several
 *           sizes, and two core threads at once. See `share`
 *   /load   use the VELCORE.VXD beside the program if none is installed
 * Writes VCBENCH.TXT beside the program unless /log is given. A window
 * program, because a console window can upset some display drivers.
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "velocitycore/phase1.h"
#include "velocitycore/velcore.h"

#define VERTICES 64
#define TARGET_CYCLES 37800ul
#define LIMIT_MS 2000ul

extern vc_u32 cycles(void);
#pragma aux cycles = ".586" "rdtsc" value [eax] modify [edx];

/* In vcAlloc memory, so the worker reaches it. */
struct bench {
    volatile vc_u32 ready;
    volatile vc_u32 done;
    volatile vc_u32 started_at;
    volatile vc_u32 work_cycles;
    vc_u32 rounds;
    float matrix[16];
    float in[VERTICES * 4];
    float out[VERTICES * 4];
};

struct sums {
    vc_u32 pieces;
    double signal, start, work, trip;
    vc_u32 least_trip;
    vc_u32 late; /* pieces not done within LIMIT_MS */
    double caller; /* the caller's own steps in its gaps */
};

static FILE *out;
static VC_CLIENT *vc;
static VC_INFO info;
static struct bench *b;
static volatile vc_u32 sink;
static vc_u32 gap_cycles = 150000ul;
static vc_u32 spin_us = VC_SPIN_DEFAULT;

/* ---- runs on the worker as well ---- */

/* A transform of VERTICES vertices by a 4x4 matrix, `rounds` times: arithmetic
 * on data in the first-level cache, like a batch build. */
static void work(struct bench *w)
{
    vc_u32 r;
    vc_u32 v;
    const float *m = w->matrix;

    for (r = 0; r < w->rounds; r++) {
        for (v = 0; v < VERTICES * 4; v += 4) {
            const float *i = &w->in[v];
            float *o = &w->out[v];

            o[0] = m[0] * i[0] + m[4] * i[1] + m[8] * i[2] + m[12] * i[3];
            o[1] = m[1] * i[0] + m[5] * i[1] + m[9] * i[2] + m[13] * i[3];
            o[2] = m[2] * i[0] + m[6] * i[1] + m[10] * i[2] + m[14] * i[3];
            o[3] = m[3] * i[0] + m[7] * i[1] + m[11] * i[2] + m[15] * i[3];
        }
    }
}

static void __cdecl worker(VC_THREAD *self, void *arg)
{
    struct bench *w = (struct bench *)arg;

    while (vcThreadWait(self)) {
        while (w->done != w->ready) {
            vc_u32 want = w->ready;
            vc_u32 began = cycles();

            w->started_at = began;
            work(w);
            w->work_cycles = cycles() - began;
            w->done = want; /* x86 keeps stores in order */
        }
    }
}

/* ---- the normal processor ---- */

/* Works for that long; gives how many steps it did, which drops when the other
 * thread of the core is busy. */
static vc_u32 caller_work(vc_u32 how_long)
{
    vc_u32 began = cycles();
    vc_u32 x = 1;
    vc_u32 steps = 0;

    while (cycles() - began < how_long) {
        x = x * 69069ul + 1;
        steps++;
    }
    sink = x;
    return steps;
}

static void add(struct sums *s, vc_u32 signal, vc_u32 start, vc_u32 work_cycles,
                vc_u32 trip)
{
    s->pieces++;
    s->signal += signal;
    s->start += start;
    s->work += work_cycles;
    s->trip += trip;
    if (trip < s->least_trip) {
        s->least_trip = trip;
    }
}

/* way 0: a loop of vcRelax, as Velocity9x does. 1: vcWaitFor. */
static void run(VC_THREAD *thread, int way, vc_u32 gap, vc_u32 pieces, struct sums *s)
{
    vc_u32 i;

    memset(s, 0, sizeof *s);
    s->least_trip = 0xFFFFFFFFul;
    for (i = 0; i < pieces; i++) {
        vc_u32 raised;
        vc_u32 signalled;
        vc_u32 seen;
        vc_u32 want;

        if (gap) {
            s->caller += caller_work(gap);
        }
        want = b->ready + 1;
        raised = cycles();
        b->ready = want;
        vcThreadSignal(thread);
        signalled = cycles();
        if (way == 0) {
            DWORD began = 0;
            vc_u32 spins = 0;

            while (b->done != want) {
                vcRelax();
                if (++spins == 100000ul) {
                    began = GetTickCount();
                } else if (spins > 100000ul && (spins & 1023) == 0 &&
                           GetTickCount() - began > LIMIT_MS) {
                    break;
                }
            }
        } else {
            vcWaitFor(vc, &b->done, want, LIMIT_MS);
        }
        seen = cycles();
        if (b->done != want) {
            s->late++;
            return;
        }
        add(s, signalled - raised, b->started_at - raised, b->work_cycles, seen - raised);
    }
}

static void show(const char *name, const struct sums *s)
{
    double n = s->pieces ? s->pieces : 1;

    fprintf(out, "  %-34s %6lu pieces: signal %6.0f, start %6.0f, work %6.0f, trip %6.0f"
                 " (least %lu), caller %.0f steps%s\n",
            name, s->pieces, s->signal / n, s->start / n, s->work / n, s->trip / n,
            s->least_trip == 0xFFFFFFFFul ? 0ul : s->least_trip, s->caller / n,
            s->late ? ", STOPPED: a piece was late" : "");
    fflush(out);
}

/* As in VCTEST: loaded only while this runs, and not over an installed one. */
static void load_driver(void)
{
    char path[MAX_PATH + 24] = "\\\\.\\";
    HANDLE installed = CreateFile("\\\\.\\VELCORE", 0, 0, NULL, 0, 0, NULL);

    if (installed != INVALID_HANDLE_VALUE) {
        CloseHandle(installed);
        fprintf(out, "the driver was loaded already\n");
        return;
    }
    GetModuleFileName(NULL, path + 4, MAX_PATH);
    strcpy(strrchr(path, '\\') + 1, "VELCORE.VXD");
    /* Left open: Windows closes it, and so unloads the driver, when this ends. */
    installed = CreateFile(path, 0, 0, NULL, 0, FILE_FLAG_DELETE_ON_CLOSE, NULL);
    fprintf(out, "the driver beside the program: %s\n",
            installed != INVALID_HANDLE_VALUE ? "loaded" : "NOT loaded");
}

/* Stops the cores, and starts them sleeping with HLT if asked. Only possible
 * with no client. Without HLT the first client starts them as usual. */
static int restart(int halt)
{
    HANDLE driver = CreateFile("\\\\.\\VELCORE", 0, 0, NULL, 0, 0, NULL);
    struct velcore_start_request request;
    struct velcore_cores_report report;
    DWORD got = 0;
    int ok;

    if (driver == INVALID_HANDLE_VALUE) {
        return 0;
    }
    memset(&request, 0, sizeof request);
    request.bytes = sizeof request;
    request.policy = VC_POLICY_ALL_THREADS;
    request.limit = VC_MAX_WORKERS;
    request.sleep = VELCORE_SLEEP_HALT;
    memset(&report, 0, sizeof report);
    ok = DeviceIoControl(driver, VELCORE_DIOC_CORES_STOP, NULL, 0, &report, sizeof report,
                         &got, NULL) &&
         (!halt || DeviceIoControl(driver, VELCORE_DIOC_CORES_START, &request,
                                   sizeof request, &report, sizeof report, &got, NULL)) &&
         report.result == VELCORE_OK;
    CloseHandle(driver);
    return ok;
}

/* ---- /share: what it costs to divide work ---- */

#define PIECES_MOST 20000
#define REPEATS 101

struct loop {
    vc_u32 steps;     /* of each piece */
    vc_u32 slow_from; /* these pieces take 20 times as long */
    vc_u32 slow_to;
};
static struct loop loop;
static vc_u32 results[PIECES_MOST];
static vc_u32 expected[PIECES_MOST];

/* Runs on every core. */
static void __cdecl piece(void *arg, vc_u32 index)
{
    const struct loop *l = (const struct loop *)arg;
    vc_u32 steps = index >= l->slow_from && index < l->slow_to ? l->steps * 20 : l->steps;
    vc_u32 x = index;

    while (steps--) {
        x = x * 69069ul + 1;
    }
    results[index] = x;
}

/* A thread that answers each signal at once. Its words have their own lines, so
 * that what is measured is the library's part. */
struct echo {
    volatile vc_u32 ready;
    vc_u32 pad1[31];
    volatile vc_u32 done;
    vc_u32 pad2[31];
};
static struct echo echo[2];

static void __cdecl echo_thread(VC_THREAD *self, void *arg)
{
    struct echo *e = (struct echo *)arg;

    while (vcThreadWait(self)) {
        e->done = e->ready;
    }
}

static int by_size(const void *a, const void *b)
{
    vc_u32 x = *(const vc_u32 *)a;
    vc_u32 y = *(const vc_u32 *)b;

    return x < y ? -1 : x > y;
}

static void share_loop(const char *name, vc_u32 count, vc_u32 steps, int uneven)
{
    static vc_u32 took[REPEATS];
    vc_u32 alone = 0xFFFFFFFFul;
    vc_u32 i;
    vc_u32 r;
    vc_u32 wrong = 0;

    loop.steps = steps;
    loop.slow_from = uneven ? count / 2 : count;
    loop.slow_to = uneven ? count / 2 + count / 32 : count;
    for (r = 0; r < 5; r++) {
        vc_u32 began = cycles();

        for (i = 0; i < count; i++) {
            piece(&loop, i);
        }
        began = cycles() - began;
        alone = began < alone ? began : alone;
    }
    memcpy(expected, results, count * sizeof results[0]);
    for (r = 0; r < REPEATS; r++) {
        vc_u32 began;

        memset(results, 0, count * sizeof results[0]);
        began = cycles();
        if (vcParallelFor(vc, piece, &loop, count, 0, 0) != VC_DONE) {
            wrong++;
        }
        took[r] = cycles() - began;
        wrong += memcmp(expected, results, count * sizeof results[0]) != 0;
    }
    qsort(took, REPEATS, sizeof took[0], by_size);
    fprintf(out, "  %-22s %6lu x %5lu steps: alone %9lu, shared: least %9lu, middle %9lu,"
                 " 9 of 10 under %9lu%s\n",
            name, count, steps, alone, took[0], took[REPEATS / 2], took[REPEATS * 9 / 10],
            wrong ? ", WRONG RESULTS" : "");
    fflush(out);
}

static void share_threads(vc_u32 rounds)
{
    VC_THREAD *thread[2];
    vc_u32 began;
    vc_u32 r;
    vc_u32 i;

    if (info.workers < 3) { /* one is kept for jobs */
        fprintf(out, "  two core threads: needs three workers\n");
        return;
    }
    for (i = 0; i < 2; i++) {
        thread[i] = vcThreadStart(vc, echo_thread, &echo[i], 0);
        if (!thread[i] || !vcThreadOnWorker(thread[i])) {
            fprintf(out, "  two core threads: not started\n");
            return;
        }
    }
    began = cycles();
    for (r = 1; r <= rounds; r++) {
        for (i = 0; i < 2; i++) {
            echo[i].ready = r;
            vcThreadSignal(thread[i]);
        }
        for (i = 0; i < 2; i++) {
            if (!vcWaitFor(vc, &echo[i].done, r, LIMIT_MS)) {
                fprintf(out, "  two core threads: LATE in round %lu\n", r);
                r = rounds;
                break;
            }
        }
    }
    fprintf(out, "  two core threads answering at once: %lu cycles a round, of %lu\n",
            (cycles() - began) / rounds, rounds);
    vcThreadStop(thread[0], 2000);
    vcThreadStop(thread[1], 2000);
}

/* Each line twice, in turn, to see how much it varies. */
static void share(void)
{
    int r;

    fprintf(out, "cycles for a whole vcParallelFor, %d of each:\n", REPEATS);
    for (r = 0; r < 2; r++) {
        share_loop("tiny pieces", 20000, 5, 0);
        share_loop("small pieces", 10000, 50, 0);
        share_loop("pixels", 2000, 500, 0);
        share_loop("rows", 240, 5000, 0);
        share_loop("few pieces", 16, 50000ul, 0);
        share_loop("uneven small pieces", 10000, 50, 1);
        share_loop("uneven rows", 240, 5000, 1);
        /* A whole screen, where the last run of rows decides when it ends. */
        share_loop("screen", 768, 5000, 0);
        share_loop("uneven screen", 768, 5000, 1);
        share_loop("uneven large screen", 1200, 10000, 1);
        share_threads(100000ul);
    }
}

int PASCAL WinMain(HINSTANCE instance, HINSTANCE before, LPSTR line, int show_how)
{
    static const char *const kinds[] = { "core", "hyperthread", "core 0's hyperthread" };
    char path[MAX_PATH] = "";
    vc_u32 pieces = 20000;
    VC_THREAD *thread;
    struct sums s;
    vc_u32 i;
    vc_u32 here;
    int halt = 0;
    int sharing = 0;
    int loading = 0;
    char name[64];
    char *word;

    instance = instance;
    before = before;
    show_how = show_how;
    for (word = strtok(line, " "); word; word = strtok(NULL, " ")) {
        if (stricmp(word, "/log") == 0 && (word = strtok(NULL, " ")) != NULL) {
            strncpy(path, word, sizeof path - 1);
        } else if (stricmp(word, "/pieces") == 0 && (word = strtok(NULL, " ")) != NULL) {
            pieces = strtoul(word, NULL, 10);
        } else if (stricmp(word, "/gap") == 0 && (word = strtok(NULL, " ")) != NULL) {
            gap_cycles = strtoul(word, NULL, 10);
        } else if (stricmp(word, "/spin") == 0 && (word = strtok(NULL, " ")) != NULL) {
            spin_us = strtoul(word, NULL, 10);
        } else if (stricmp(word, "/halt") == 0) {
            halt = 2;
        } else if (stricmp(word, "/fresh") == 0) {
            halt = 1;
        } else if (stricmp(word, "/share") == 0) {
            sharing = 1;
        } else if (stricmp(word, "/load") == 0) {
            loading = 1;
        }
    }
    if (!path[0]) {
        GetModuleFileName(NULL, path, MAX_PATH);
        strcpy(strrchr(path, '\\') + 1, "VCBENCH.TXT");
    }
    out = fopen(path, "w");
    if (!out) {
        return 2;
    }
    if (loading) {
        load_driver();
    }
    if (halt) {
        fprintf(out, "cores %s: %s\n", halt == 2 ? "restarted with HLT" : "stopped",
                restart(halt == 2) ? "yes" : "NO");
    }
    vc = vcOpen(VC_API_VERSION);
    if (!vc) {
        fprintf(out, "vcOpen failed\n");
        return 2;
    }
    memset(&info, 0, sizeof info);
    info.bytes = sizeof info;
    vcGetInfo(vc, &info);
    fprintf(out, "driver %lx, %lu workers (%s), %lu cycles a microsecond, vcWaitFor %s\n",
            info.driver_version, info.workers, vcReason(info.reason), info.cycles_per_us,
            vcHas(vc, VC_FEATURE_WAIT_FOR) ? "can give the core up" : "spins");
    for (i = 0; i < info.workers; i++) {
        fprintf(out, "  worker %lu: %s\n", i, kinds[info.worker[i].kind % 3]);
    }
    if (sharing) {
        share();
        vcClose(vc);
        fprintf(out, "end\n");
        fclose(out);
        return 0;
    }
    b = (struct bench *)vcAlloc(vc, sizeof *b);
    if (!b) {
        fprintf(out, "vcAlloc failed\n");
        return 2;
    }
    memset(b, 0, sizeof *b);
    for (i = 0; i < 16; i++) {
        b->matrix[i] = (float)(i % 5) * 0.25f + 0.5f;
    }
    for (i = 0; i < VERTICES * 4; i++) {
        b->in[i] = (float)i * 0.125f;
    }

    /* As long as TARGET_CYCLES on the normal processor, with the worker asleep. */
    b->rounds = 1;
    here = 0xFFFFFFFFul;
    for (i = 0; i < 50; i++) {
        vc_u32 began = cycles();

        work(b);
        if (cycles() - began < here) {
            here = cycles() - began;
        }
    }
    b->rounds = TARGET_CYCLES / (here ? here : 1);
    if (!b->rounds) {
        b->rounds = 1;
    }
    {
        double sum = 0;

        for (i = 0; i < 200; i++) {
            vc_u32 began = cycles();

            work(b);
            sum += cycles() - began;
        }
        fprintf(out, "work on the normal processor: %.0f cycles (%lu rounds)\n", sum / 200,
                b->rounds);
    }
    {
        double sum = 0;

        for (i = 0; i < 1000; i++) {
            vc_u32 began = cycles();

            vcGetInfo(vc, &info);
            sum += cycles() - began;
        }
        fprintf(out, "a call to the driver (vcGetInfo): %.0f cycles\n", sum / 1000);
    }

    thread = vcThreadStart(vc, worker, b, 0);
    if (!thread) {
        fprintf(out, "vcThreadStart failed\n");
        return 2;
    }
    vcThreadSpin(thread, spin_us);
    fprintf(out, "core thread on a worker: %s, looks %s\n", vcThreadOnWorker(thread) ? "yes" : "no",
            spin_us == VC_SPIN_DEFAULT ? "the default time" : "as asked");
    if (spin_us != VC_SPIN_DEFAULT) {
        fprintf(out, "  for %lu us\n", spin_us);
    }
    fprintf(out, "cycles per piece, averages:\n");
    fflush(out);
    for (i = 0; i < 2; i++) { /* twice, in turn, to see how much they vary */
        run(thread, 0, 0, pieces, &s);
        show("vcRelax loop, no gap", &s);
        run(thread, 1, 0, pieces, &s);
        show("vcWaitFor, no gap", &s);
        sprintf(name, "vcRelax loop, %lu cycle gap", gap_cycles);
        run(thread, 0, gap_cycles, pieces / 4, &s);
        show(name, &s);
        sprintf(name, "vcWaitFor, %lu cycle gap", gap_cycles);
        run(thread, 1, gap_cycles, pieces / 4, &s);
        show(name, &s);
    }
    fprintf(out, "stop: %lu\n", vcThreadStop(thread, 2000));
    vcClose(vc);
    fprintf(out, "end\n");
    fclose(out);
    return 0;
}
