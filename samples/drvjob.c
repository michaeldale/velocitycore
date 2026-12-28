/*
 * DRVJOB.EXE: loads DRVJOB.VXD from its own folder, asks it for one job and
 * checks the answer. The driver is what to read: drvjob.asm.
 * Exit code 0: the answer is right.
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <string.h>

#define DRVJOB_RUN 1
#define WORDS 65536ul

/* The same sum as `work` in drvjob.asm. */
static unsigned long expected(void)
{
    unsigned long value = 1;
    unsigned long sum = 0;
    unsigned long i;

    for (i = WORDS - 1; i; i--) {
        value = value * 69069ul + 1;
        sum = ((sum << 1) | (sum >> 31)) ^ value;
    }
    return sum;
}

int main(void)
{
    char path[MAX_PATH + 24] = "\\\\.\\";
    HANDLE device;
    unsigned long answer[2] = { 0, 0 };
    DWORD got = 0;
    int right;

    GetModuleFileName(NULL, path + 4, MAX_PATH);
    strcpy(strrchr(path, '\\') + 1, "DRVJOB.VXD");
    device = CreateFile(path, 0, 0, NULL, 0, FILE_FLAG_DELETE_ON_CLOSE, NULL);
    if (device == INVALID_HANDLE_VALUE) {
        printf("DRVJOB.VXD did not load (error %lu)\n", GetLastError());
        return 2;
    }
    if (!DeviceIoControl(device, DRVJOB_RUN, NULL, 0, answer, sizeof answer, &got, NULL)) {
        printf("DRVJOB.VXD failed (error %lu)\n", GetLastError());
        CloseHandle(device);
        return 2;
    }
    CloseHandle(device); /* unloads it */
    right = answer[0] == expected();
    printf("The driver ran its job on %s. The sum is %08lX, %s\n",
           answer[1] ? "another core" : "the normal processor", answer[0],
           right ? "right" : "WRONG");
    return right ? 0 : 1;
}
