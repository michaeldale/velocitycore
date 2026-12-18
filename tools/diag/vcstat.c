/*
 * VCSTAT.EXE: asks an installed VELCORE.VXD what Windows has told it to do.
 * "VCSTAT /load" loads the copy beside the program first. Prints to standard
 * output. Exit code: 0 answered, 1 driver not loaded, 2 it did not answer.
 */
#include <windows.h>
#include <stdio.h>
#include <string.h>

#include "velocitycore/phase0.h"

int main(int argc, char **argv)
{
    struct velcore_state state;
    DWORD got = 0;
    HANDLE driver;
    int load = argc > 1 && stricmp(argv[1], "/load") == 0;

    /* Without ".VXD" the name only matches a driver that is already loaded. */
    driver = CreateFile(load ? "\\\\.\\VELCORE.VXD" : "\\\\.\\VELCORE", 0, 0,
                        NULL, 0, FILE_FLAG_DELETE_ON_CLOSE, NULL);
    if (driver == INVALID_HANDLE_VALUE) {
        printf("VELCORE is not loaded (error %lu)\n", GetLastError());
        return 1;
    }
    memset(&state, 0, sizeof state);
    if (!DeviceIoControl(driver, VELCORE_DIOC_STATE, NULL, 0, &state,
                         sizeof state, &got, NULL) || got < VELCORE_STATE_OLD_BYTES) {
        printf("VELCORE did not answer (error %lu)\n", GetLastError());
        CloseHandle(driver);
        return 2;
    }
    printf("VELCORE %lu.%lu.%lu is loaded\n", state.version >> 16,
           (state.version >> 8) & 255, state.version & 255);
    state.build[sizeof state.build - 1] = 0;
    printf("build: %s\n", got >= sizeof state ? state.build
                                              : "not given (a driver from before 19 Dec 2026)");
    printf("devnodes=%lu load_type=%lu register=%ld\n", state.devnodes,
           state.load_type, (long)state.register_result);
    printf("starts=%lu stops=%lu removes=%lu shutdowns=%lu last=%ld active=%lu\n",
           state.starts, state.stops, state.removes, state.shutdowns,
           (long)state.last_function, state.active);
    CloseHandle(driver);
    return 0;
}
