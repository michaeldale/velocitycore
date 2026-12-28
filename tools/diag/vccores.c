/*
 * VCCORES.EXE: tests starting, sleeping, waking and stopping cores.
 *   VCCORES              start, wake each worker, show the report, stop
 *   VCCORES /cycles N    start, wake and stop N times, and check each one
 *   VCCORES /break       a fault, then a hang, each stopped and started again
 *   VCCORES /leave       start and leave them running (for shutdown tests)
 *   VCCORES /stop        stop them
 * Add: /all  use hyperthreads   /halt or /mwait  how to sleep   /wait N  microseconds
 *      /load use the VELCORE.VXD beside the program if none is installed
 * Exit code: 0 passed, 1 failed, 2 no driver, 3 nothing to start.
 */
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "velocitycore/phase1.h"

static HANDLE driver;
static struct velcore_start_request request;
static struct velcore_cores_report report;

static const char *const results[] = {
    "ok", "no CPUID, MSRs or time-stamp counter", "only one core",
    "x2APIC mode is not supported", "the local APIC could not be switched on",
    "no memory", "no core answered", "a core could not be parked", "busy", "not started",
    "switched off", "GLSMP, smp.vxd, APEMU or w9xSMP has the cores", "suspended"
};
static const char *const sources[] = { "no table", "ACPI table", "MP table",
                                       "trying the IDs no table lists" };
static const char *const kinds[] = { "core", "hyperthread", "core 0's hyperthread" };
static const char *const states[] = { "no answer", "starting", "idle", "stopped",
                                      "FAULTED", "busy" };

static int call(DWORD code, void *in, DWORD in_bytes, void *out, DWORD out_bytes)
{
    DWORD got = 0;

    if (!DeviceIoControl(driver, code, in, in_bytes, out, out_bytes, &got, NULL)) {
        printf("The driver refused request %lu (error %lu)\n", code, GetLastError());
        return 0;
    }
    return 1;
}

static vc_u32 get_report(void)
{
    memset(&report, 0, sizeof report);
    if (!call(VELCORE_DIOC_CORES_REPORT, NULL, 0, &report, sizeof report) ||
        report.bytes != sizeof report) {
        printf("The report has the wrong size\n");
        exit(1);
    }
    return report.result;
}

static vc_u32 start(void)
{
    return call(VELCORE_DIOC_CORES_START, &request, sizeof request, NULL, 0)
               ? get_report() : VELCORE_BUSY;
}

static vc_u32 stop(void)
{
    return call(VELCORE_DIOC_CORES_STOP, NULL, 0, NULL, 0) ? get_report()
                                                           : VELCORE_BUSY;
}

static void show(void)
{
    vc_u32 i;

    printf("Found by %s. Core 0 has APIC ID %lu, APIC version %08lX, left %s by Windows.\n",
           sources[report.source & 3], report.boot_apic_id, report.apic_version,
           report.apic_was_on ? "on" : "off");
    printf("%lu cycles in a microsecond. Sleep: %s. Parking place: %05lX.\n",
           report.cycles_per_us, report.mwait ? "MWAIT" : "HLT", report.rom_halt);
    for (i = 0; i < report.count; i++) {
        const struct velcore_worker_report *w = &report.worker[i];

        printf("  worker %lu: APIC ID %lu, %s, %s, stage %lu, started in %lu us, "
               "%lu wakes, %lu settings changed, %lu still wrong\n",
               i, w->apic_id, kinds[w->kind % 3], states[w->state % 6], w->stage,
               w->start_us, w->wakes, w->different, w->remaining);
        if (w->state == VELCORE_WORKER_FAULTED) {
            printf("    fault %lu, error %lX, at %08lX, address %08lX\n", w->vector,
                   w->error, w->eip, w->cr2);
        }
    }
    printf("%lu running, %lu hyperthreads left out\n", report.running, report.left_out);
}

/* Wakes every running worker `times` times. Returns how many did not answer. */
static vc_u32 ping_all(vc_u32 times)
{
    struct velcore_ping_result result;
    vc_u32 missed = 0;
    vc_u32 i;
    vc_u32 n;

    for (i = 0; i < report.count; i++) {
        if (report.worker[i].state != VELCORE_WORKER_IDLE) {
            continue;
        }
        for (n = 0; n < times; n++) {
            result.result = 0;
            if (!call(VELCORE_DIOC_CORES_PING, &i, sizeof i, &result, sizeof result) ||
                !result.result) {
                missed++;
            }
        }
    }
    return missed;
}

static int cycle(vc_u32 count)
{
    vc_u32 wanted = 0;
    vc_u32 forced = 0;
    vc_u32 i;
    DWORD began = GetTickCount();

    for (i = 1; i <= count; i++) {
        vc_u32 result = start();
        vc_u32 missed;
        vc_u32 running = report.running;

        if (i == 1) {
            wanted = running;
            show();
        }
        if (result != VELCORE_OK || running != wanted) {
            printf("Cycle %lu: start gave \"%s\", %lu of %lu running\n", i,
                   results[result % 13], running, wanted);
            show();
            return 0;
        }
        missed = ping_all(3);
        get_report();
        if (missed) {
            printf("Cycle %lu: %lu wakes were not answered\n", i, missed);
            show();
            return 0;
        }
        result = stop();
        forced += report.forced;
        if (result != VELCORE_OK || report.parked != wanted || report.running) {
            printf("Cycle %lu: stop gave \"%s\", %lu of %lu parked\n", i,
                   results[result % 13], report.parked, wanted);
            return 0;
        }
        if (i % 100 == 0) {
            printf("%lu cycles\n", i);
            fflush(stdout);
        }
    }
    printf("%lu cycles with %lu workers in %lu ms. Slowest start %lu us, slowest wake "
           "%lu us, %lu stopped by force, %lu blocks kept\n",
           count, wanted, GetTickCount() - began, report.slowest_start_us,
           report.slowest_ping_us, forced, report.blocks_kept);
    return 1;
}

/* A worker that faults or hangs must be reported, stopped and usable again. */
static int break_one(vc_u32 how)
{
    vc_u32 what[2];
    vc_u32 result = start();
    int passed = 1;

    if (result != VELCORE_OK) {
        printf("Start: %s\n", results[result % 13]);
        return 0;
    }
    what[0] = report.count - 1;
    what[1] = how;
    call(VELCORE_DIOC_CORES_BREAK, what, sizeof what, NULL, 0);
    Sleep(100);
    get_report();
    printf("After a %s:\n", how == VELCORE_BREAK_FAULT ? "fault" : "hang");
    show();
    if (how == VELCORE_BREAK_FAULT &&
        (report.worker[what[0]].state != VELCORE_WORKER_FAULTED ||
         report.worker[what[0]].vector != 14 ||
         report.worker[what[0]].cr2 != 0x7FFF0000ul)) {
        printf("The fault was not reported correctly\n");
        passed = 0;
    }
    if (how == VELCORE_BREAK_HANG &&
        report.worker[what[0]].state != VELCORE_WORKER_BUSY) {
        printf("The hang was not reported correctly\n");
        passed = 0;
    }
    result = stop();
    printf("Stop: %s, %lu parked, %lu by force\n", results[result % 13], report.parked,
           report.forced);
    if (result != VELCORE_OK || report.forced != 1) {
        passed = 0;
    }
    result = start();
    if (result != VELCORE_OK || ping_all(10)) {
        printf("The workers did not come back: %s\n", results[result % 13]);
        passed = 0;
    }
    if (stop() != VELCORE_OK || report.forced) {
        passed = 0;
    }
    return passed;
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

int main(int argc, char **argv)
{
    const char *action = "";
    vc_u32 cycles = 0;
    vc_u32 result;
    int load = 0;
    int passed;
    int i;

    request.bytes = sizeof request;
    request.limit = VC_MAX_WORKERS;
    for (i = 1; i < argc; i++) {
        if (stricmp(argv[i], "/all") == 0) {
            request.policy = VC_POLICY_ALL_THREADS;
        } else if (stricmp(argv[i], "/halt") == 0) {
            request.sleep = VELCORE_SLEEP_HALT;
        } else if (stricmp(argv[i], "/mwait") == 0) {
            request.sleep = VELCORE_SLEEP_MWAIT;
        } else if (stricmp(argv[i], "/load") == 0) {
            load = 1;
        } else if (stricmp(argv[i], "/wait") == 0 && i + 1 < argc) {
            request.wait_us = strtoul(argv[++i], NULL, 10);
        } else {
            action = argv[i];
            if (stricmp(action, "/cycles") == 0 && i + 1 < argc) {
                cycles = strtoul(argv[++i], NULL, 10);
            }
        }
    }
    driver = CreateFile("\\\\.\\VELCORE", 0, 0, NULL, 0, 0, NULL);
    if (driver != INVALID_HANDLE_VALUE && load) {
        printf("A driver is loaded already; using that, not the one here.\n");
    }
    if (driver == INVALID_HANDLE_VALUE && load) {
        driver = load_vxd("VELCORE.VXD");
    }
    if (driver == INVALID_HANDLE_VALUE) {
        printf("VELCORE is not loaded (error %lu)\n", GetLastError());
        return 2;
    }
    if (stricmp(action, "/stop") == 0) {
        result = stop();
        printf("Stop: %s, %lu parked\n", results[result % 13], report.parked);
        return result != VELCORE_OK;
    }
    if (cycles) {
        passed = cycle(cycles);
    } else if (stricmp(action, "/break") == 0) {
        passed = break_one(VELCORE_BREAK_FAULT) & break_one(VELCORE_BREAK_HANG);
    } else {
        vc_u32 missed;

        result = start();
        printf("Start: %s\n", results[result % 13]);
        show();
        if (result == VELCORE_ONE_CORE) {
            return 3;
        }
        if (result != VELCORE_OK) {
            return 1;
        }
        missed = ping_all(1000);
        get_report();
        printf("Wakes not answered: %lu. Slowest: %lu us\n", missed,
               report.slowest_ping_us);
        show();
        passed = missed == 0;
        if (stricmp(action, "/leave") == 0) {
            printf("Left running\n");
        } else {
            result = stop();
            printf("Stop: %s, %lu parked, %lu by force\n", results[result % 13],
                   report.parked, report.forced);
            passed = passed && result == VELCORE_OK && report.forced == 0;
        }
    }
    printf("%s\n", passed ? "PASSED" : "FAILED");
    CloseHandle(driver);
    return !passed;
}
