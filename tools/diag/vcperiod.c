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
 * (VCPERIOD.TXT beside the program). Exit code: 0 all granted, 1 refused, 2 no log.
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
    TIMECAPS caps;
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
    timeGetDevCaps(&caps, sizeof caps);
    fprintf(out, "timeBeginPeriod(1): %ld of %ld granted, refusal %u; periods %u to %u ms; %s\n",
            granted, count, (unsigned)refusal, caps.wPeriodMin, caps.wPeriodMax,
            leak ? "left open" : "ended");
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
