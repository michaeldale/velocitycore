/*
 * VCPERIOD.EXE: how many 1 ms timer periods Windows will still grant.
 *
 * Windows 98 SE grants timeBeginPeriod(1) 255 times and then returns 97
 * (TIMERR_NOCANDO). A period a program begins and does not end, because it
 * forgot or was killed, is not given back when it exits, only when Windows
 * restarts. 3DMark03 then stops with "Timer hardware not found."
 * (docs/issues/2026-12-19-3dmark03-timer-hardware-not-found.md).
 *
 *   VCPERIOD [/log file] [/count n] [/leak] [/hold seconds]
 *     /count n   begins up to n periods, stopping at the first refusal (1000)
 *     /leak      exits without ending them, to fill the count on purpose
 *     /hold s    waits s seconds first, so that it can be killed holding them
 * Without /leak it ends every period it began. Appends one line to the log
 * (VCPERIOD.TXT beside the program), ending in a verdict: "timer works" when
 * some were granted before Windows' refusal (97), "used up: none left" when
 * none were, "timer not answering" when the calls return values no timer
 * function gives.
 * Exit code: 0 all granted, 1 refused, 2 no log. Some ways of starting a
 * program lose the exit code, so read the line.
 * Uses no VelocityCore code: it measures Windows alone.
 */
#include <windows.h>
#include <mmsystem.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *after(const char *text, const char *name)
{
    const char *at = strstr(text, name);

    return at ? at + strlen(name) : NULL;
}

int PASCAL WinMain(HINSTANCE instance, HINSTANCE previous, LPSTR command, int show)
{
    char log[MAX_PATH + 16];
    const char *value;
    long count = 1000;
    long granted = 0;
    long i;
    int leak = strstr(command, "/leak") != NULL;
    MMRESULT refusal = TIMERR_NOERROR;
    MMRESULT caps_result;
    TIMECAPS caps;
    DWORD clock_start;
    DWORD clock_moved;
    DWORD tick_start;
    DWORD tick_moved;
    const char *verdict;
    FILE *out;
    char *slash;

    (void)instance;
    (void)previous;
    (void)show;
    GetModuleFileName(NULL, log, MAX_PATH);
    slash = strrchr(log, '\\');
    strcpy(slash ? slash + 1 : log, "VCPERIOD.TXT");
    if ((value = after(command, "/log ")) != NULL) {
        sscanf(value, "%259s", log);
    }
    if ((value = after(command, "/count ")) != NULL) {
        count = atol(value);
    }
    out = fopen(log, "a");
    if (!out) {
        return 2;
    }
    for (i = 0; i < count; i++) {
        refusal = timeBeginPeriod(1);
        if (refusal != TIMERR_NOERROR) {
            break;
        }
        granted++;
    }
    memset(&caps, 0, sizeof caps);
    caps_result = timeGetDevCaps(&caps, sizeof caps);
    /* Does the multimedia clock move? 200 ms by the system's own clock. */
    clock_start = timeGetTime();
    tick_start = GetTickCount();
    Sleep(200);
    clock_moved = timeGetTime() - clock_start;
    tick_moved = GetTickCount() - tick_start;
    /* Used up: Windows' own refusal, and the timer otherwise answers. Not
     * answering: the calls return values no timer function gives, as on the
     * i5-4570 boots 537 and 539 (refusal 4199896, periods 8 to 4200149). */
    verdict = refusal == TIMERR_NOERROR ? "all granted"
              : caps_result != TIMERR_NOERROR || refusal != TIMERR_NOCANDO ||
                caps.wPeriodMin != 1 ? "timer not answering"
              : granted == 0 ? "used up: none left"
              : "timer works";
    fprintf(out, "timeBeginPeriod(1): %ld of %ld granted, refusal %u; timeGetDevCaps %u, "
            "periods %u to %u ms; timeGetTime moved %lu ms in %lu; %s; %s\n",
            granted, count, (unsigned)refusal, (unsigned)caps_result, caps.wPeriodMin,
            caps.wPeriodMax, (unsigned long)clock_moved, (unsigned long)tick_moved,
            leak ? "left open" : "ended", verdict);
    fclose(out);
    if ((value = after(command, "/hold ")) != NULL) {
        Sleep((DWORD)atol(value) * 1000ul);
    }
    if (!leak) {
        for (i = 0; i < granted; i++) {
            timeEndPeriod(1);
        }
    }
    return granted == count ? 0 : 1;
}
