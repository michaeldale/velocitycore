/*
 * Host tests for how the library shares a loop and lays out what cores share.
 * The library is included, not linked, because these parts are private to it.
 * Windows threads stand in for the workers.
 */
#include <stdio.h>
#include <string.h>

#include "../../src/lib/velcore.c"

static int failures;
static int checks;

/* A function, because most of these are constants, which an `if` would warn of. */
static void check(int good, int line, const char *text)
{
    checks++;
    if (!good) {
        failures++;
        printf("FAIL line %d: %s\n", line, text);
    }
}
#define CHECK(condition) check((condition) != 0, __LINE__, #condition)
#define FAIL(text) check(0, __LINE__, text)

#define MOST 100000ul
#define DRAWERS 4

static volatile vc_u32 times[MOST + 64]; /* the end must stay 0 */
static struct shared shared; /* only its layout matters: a program's is on a page */

static void test_layout(void)
{
    vc_u32 at = (vc_u32)&shared;

    /* The driver of 0.1.0 gives 2,048 bytes, and version 1 is frozen. */
    CHECK(sizeof(struct shared) <= 2048);
    CHECK(sizeof(struct vc_slot) * 32 + sizeof(struct shared) <= 4096);
    CHECK(((vc_u32)&shared.parallel[1] - at) % 64 == 0);
    /* What every core writes is on another line than what every core reads. */
    CHECK(((vc_u32)&shared.parallel[0].next - at) / 64 !=
          ((vc_u32)&shared.parallel[0].count - at) / 64);
    CHECK(((vc_u32)&shared.parallel[0].next - at) / 64 !=
          ((vc_u32)&shared.parallel[0].fn - at) / 64);
    CHECK(((vc_u32)&shared.parallel[0].arg - at) / 64 !=
          ((vc_u32)&shared.parallel[1].next - at) / 64);
}

static void test_length(void)
{
    vc_u32 count;
    vc_u32 drawers;

    for (drawers = 1; drawers <= VC_INFO_WORKERS + 1; drawers++) {
        for (count = 1; count < 20000; count++) {
            plan_runs(&shared.parallel[0], count, drawers);
            /* At most a 64th of a core's fair share, so that none is left with a
             * long tail; and loops of few pieces go one at a time, as before. */
            if (shared.parallel[0].run < 1 || shared.parallel[0].run > RUN_MOST ||
                (shared.parallel[0].run > 1 &&
                 shared.parallel[0].run * 64 * drawers > count)) {
                FAIL("a run is too long");
                return;
            }
        }
    }
    plan_runs(&shared.parallel[0], 511, 4);
    CHECK(shared.parallel[0].run == 1);
    plan_runs(&shared.parallel[0], 0xFFFFFFFFul, 4);
    CHECK(shared.parallel[0].run == RUN_MOST);
}

/* `arg` is the index of a slow piece: its core comes back when the others have
 * done all but the end of the loop. */
static void __cdecl mark(void *arg, vc_u32 index)
{
    vcAdd(&times[index], 1);
    if (index == (vc_u32)arg) {
        Sleep(20);
    }
}

static DWORD WINAPI drawer(LPVOID arg)
{
    job_code(arg);
    return 0;
}

static void test_once_each(void)
{
    static const vc_u32 counts[] = { 1, 2, 3, 63, 64, 65, 240, 511, 513, 1000, 9999, MOST - 1 };
    vc_u32 c;
    vc_u32 round;
    vc_u32 i;

    for (c = 0; c < sizeof counts / sizeof counts[0]; c++) {
        for (round = 0; round < 50; round++) {
            struct parallel *p = &shared.parallel[round % 4];
            HANDLE threads[DRAWERS];
            DWORD id;
            vc_u32 wrong = 0;

            memset((void *)times, 0, sizeof times);
            plan_runs(p, counts[c], DRAWERS);
            p->arg = (void *)(round < 48 ? MOST : round == 48 ? 0 : counts[c] / 2);
            p->fn = mark;
            for (i = 0; i < DRAWERS; i++) {
                threads[i] = CreateThread(NULL, 0, drawer, p, 0, &id);
            }
            WaitForMultipleObjects(DRAWERS, threads, TRUE, 30000);
            for (i = 0; i < DRAWERS; i++) {
                CloseHandle(threads[i]);
            }
            for (i = 0; i < MOST + 64; i++) {
                wrong += times[i] != (i < counts[c]);
            }
            if (wrong || p->next < p->count) {
                printf("%lu of %lu indexes ran not exactly once\n", wrong, counts[c]);
                FAIL("every index once");
                return;
            }
        }
    }
}

/* With no driver, as on this PC: the whole call. */
static void test_whole_call(void)
{
    VC_CLIENT *client = vcOpen(VC_API_VERSION);
    vc_u32 i;
    vc_u32 wrong = 0;

    CHECK(client != NULL);
    memset((void *)times, 0, sizeof times);
    CHECK(vcParallelFor(client, mark, NULL, MOST, 0, 0) == VC_DONE);
    for (i = 0; i < MOST; i++) {
        wrong += times[i] != 1;
    }
    CHECK(wrong == 0);
    vcClose(client);
}

int main(void)
{
    test_layout();
    test_length();
    test_once_each();
    test_whole_call();
    printf("share: %d checks, %d failed\n", checks, failures);
    return failures != 0;
}
