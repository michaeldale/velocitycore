/*
 * VCSETUP.EXE: installs, updates or removes VelocityCore without the wizard.
 *   VCSETUP            asks what to do
 *   VCSETUP /install   installs, or updates an older version. Leaves a newer one
 *   VCSETUP /update    the same as /install, and says how it went. VCUPDATE starts it
 *   VCSETUP /driver    the same as /install, the driver only, for other products' setups
 *   VCSETUP /remove
 *   VCSETUP /list      shows the installed VelocityCore devices, the build Windows has
 *                      loaded and the size, CRC32, SHA-256 and build of the file on disk
 * With the others it shows no window. Writes VCSETUP.LOG beside the program, or
 * in the temporary folder if it cannot.
 * Exit code: 0 done, 1 failed, 3 done but Windows must restart (for /list: the
 * loaded driver is not the build on disk).
 *
 * SETUPAPI.DLL is loaded by hand: Windows 95 may not have these functions.
 */
#define INITGUID
#include <windows.h>
#include <setupapi.h>
#include <shlobj.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "velocitycore/build.h"
#include "velocitycore/panel.h"
#include "velocitycore/phase0.h"

#define HARDWARE_ID "ROOT\\VELCORE"
#define DEVICE_NAME "VelocityCore multi-core driver"
#define CLASS_KEY "System\\CurrentControlSet\\Services\\Class\\System"
#define DEVICE_KEY "Enum\\ROOT\\SYSTEM"
#define SETTINGS_KEY "Software\\VelocityCore"

static const GUID system_class = {
    0x4d36e97dL, 0xe325, 0x11ce, { 0xbf, 0xc1, 0x08, 0x00, 0x2b, 0xe1, 0x03, 0x18 }
};

typedef DWORD (WINAPI *locate_fn)(DWORD *, char *, DWORD);
typedef DWORD (WINAPI *reenumerate_fn)(DWORD, DWORD);
typedef HDEVINFO (WINAPI *get_class_fn)(const GUID *, PCSTR, HWND, DWORD);
typedef BOOL (WINAPI *enum_device_fn)(HDEVINFO, DWORD, PSP_DEVINFO_DATA);
typedef BOOL (WINAPI *get_property_fn)(HDEVINFO, PSP_DEVINFO_DATA, DWORD, PDWORD,
                                       PBYTE, DWORD, PDWORD);
typedef BOOL (WINAPI *call_class_fn)(UINT, HDEVINFO, PSP_DEVINFO_DATA);
typedef BOOL (WINAPI *get_params_fn)(HDEVINFO, PSP_DEVINFO_DATA,
                                     PSP_DEVINSTALL_PARAMS_A);
typedef BOOL (WINAPI *set_class_params_fn)(HDEVINFO, PSP_DEVINFO_DATA,
                                           PSP_CLASSINSTALL_HEADER, DWORD);
typedef BOOL (WINAPI *destroy_list_fn)(HDEVINFO);

static get_class_fn get_class;
static enum_device_fn enum_device;
static get_property_fn get_property;
static call_class_fn call_class;
static get_params_fn get_params;
static set_class_params_fn set_class_params;
static destroy_list_fn destroy_list;

static FILE *record; /* 0 if there is nowhere to write it */
static char record_path[MAX_PATH + 16];
static int must_restart;

static void say(const char *format, ...)
{
    va_list arguments;

    if (!record) {
        return;
    }
    va_start(arguments, format);
    vfprintf(record, format, arguments);
    va_end(arguments);
    fflush(record);
}

static void end_record(void)
{
    if (record) {
        fclose(record);
        record = NULL;
    }
}

/* Reports a step and hands its result on. */
static BOOL step(const char *what, BOOL worked)
{
    if (worked) {
        say("%s: ok\n", what);
    } else {
        say("%s: FAILED, error %08lX\n", what, GetLastError());
    }
    return worked;
}

static BOOL load_setupapi(void)
{
    HMODULE library = LoadLibrary("SETUPAPI.DLL");
    int missing = 0;

    if (!library) {
        say("SETUPAPI.DLL: not found\n");
        return FALSE;
    }
#define LOAD(variable, type, name) \
    variable = (type)GetProcAddress(library, name); \
    if (!variable) { \
        say("SETUPAPI.DLL has no %s\n", name); \
        missing++; \
    }
    LOAD(get_class, get_class_fn, "SetupDiGetClassDevsA");
    LOAD(enum_device, enum_device_fn, "SetupDiEnumDeviceInfo");
    LOAD(get_property, get_property_fn, "SetupDiGetDeviceRegistryPropertyA");
    LOAD(call_class, call_class_fn, "SetupDiCallClassInstaller");
    LOAD(get_params, get_params_fn, "SetupDiGetDeviceInstallParamsA");
    LOAD(set_class_params, set_class_params_fn, "SetupDiSetClassInstallParamsA");
    LOAD(destroy_list, destroy_list_fn, "SetupDiDestroyDeviceInfoList");
#undef LOAD
    return missing == 0;
}

static void note_restart(HDEVINFO list, SP_DEVINFO_DATA *device)
{
    SP_DEVINSTALL_PARAMS_A params;

    memset(&params, 0, sizeof params);
    params.cbSize = sizeof params;
    if (get_params(list, device, &params) &&
        (params.Flags & (DI_NEEDRESTART | DI_NEEDREBOOT))) {
        say("Windows asks for a restart\n");
        must_restart = 1;
    }
}

/* Steps to the next VelocityCore device at or after *index. */
static BOOL next_device(HDEVINFO list, DWORD *index, SP_DEVINFO_DATA *device)
{
    char id[512];

    for (;; (*index)++) {
        device->cbSize = sizeof *device;
        if (!enum_device(list, *index, device)) {
            return FALSE;
        }
        memset(id, 0, sizeof id);
        if (get_property(list, device, SPDRP_HARDWAREID, NULL, (PBYTE)id,
                         sizeof id - 2, NULL) &&
            stricmp(id, HARDWARE_ID) == 0) {
            (*index)++;
            return TRUE;
        }
    }
}

static int list_devices(void)
{
    HDEVINFO list = get_class(&system_class, NULL, NULL, 0);
    SP_DEVINFO_DATA device;
    DWORD index = 0;
    int count = 0;
    char name[256];

    if (list == INVALID_HANDLE_VALUE) {
        step("Open the System class", FALSE);
        return -1;
    }
    while (next_device(list, &index, &device)) {
        memset(name, 0, sizeof name);
        get_property(list, &device, SPDRP_DRIVER, NULL, (PBYTE)name,
                     sizeof name - 1, NULL);
        say("Device %d: devnode %08lX, class key %s\n", ++count, device.DevInst, name);
    }
    say("VelocityCore devices: %d\n", count);
    destroy_list(list);
    return count;
}

static BOOL set_text(HKEY key, const char *name, const char *value)
{
    return RegSetValueEx(key, name, 0, REG_SZ, (const BYTE *)value,
                         strlen(value) + 1) == ERROR_SUCCESS;
}

/* Creates the first free four-digit key under HKLM\<parent>. */
static BOOL create_numbered(const char *parent, HKEY *key, char *path)
{
    DWORD made;
    int i;

    for (i = 0; i < 10000; i++) {
        sprintf(path, "%s\\%04d", parent, i);
        if (RegCreateKeyEx(HKEY_LOCAL_MACHINE, path, 0, NULL, 0, KEY_ALL_ACCESS,
                           NULL, key, &made) != ERROR_SUCCESS) {
            return FALSE;
        }
        if (made == REG_CREATED_NEW_KEY) {
            return TRUE;
        }
        RegCloseKey(*key);
    }
    return FALSE;
}

/* ---- versions ---- */

/* Both kinds of file have "VelocityCore 1.2.3" in them. 0: not found. */
static DWORD file_version(const char *path)
{
    static const char mark[] = "VelocityCore ";
    FILE *f = fopen(path, "rb");
    unsigned n[3];
    char text[32];
    DWORD version = 0;
    unsigned match = 0;
    int c;

    if (!f) {
        return 0;
    }
    while (!version && (c = fgetc(f)) != EOF) {
        match = c == mark[match] ? match + 1 : c == mark[0] ? 1 : 0;
        if (match == sizeof mark - 1) {
            long at = ftell(f);

            match = 0;
            memset(text, 0, sizeof text);
            fread(text, 1, sizeof text - 1, f);
            if (sscanf(text, "%u.%u.%u", &n[0], &n[1], &n[2]) == 3) {
                version = ((DWORD)n[0] << 16) | (n[1] << 8) | n[2];
            }
            fseek(f, at, SEEK_SET);
        }
    }
    fclose(f);
    return version;
}

/* Test versions can have the same number and not be the same. */
static BOOL same_file(const char *one, const char *two)
{
    FILE *a = fopen(one, "rb");
    FILE *b = fopen(two, "rb");
    int c = 0;
    BOOL same = a && b;

    while (same && c != EOF) {
        c = fgetc(a);
        same = c == fgetc(b);
    }
    if (a) {
        fclose(a);
    }
    if (b) {
        fclose(b);
    }
    return same;
}

/* The driver Windows has loaded. Drivers before 19 Dec 2026 give no build. */
struct loaded {
    BOOL open;
    DWORD version;
    char build[64];
};

static void read_loaded(struct loaded *now)
{
    struct velcore_state state;
    DWORD got = 0;
    HANDLE driver = CreateFile("\\\\.\\VELCORE", 0, 0, NULL, 0, 0, NULL);

    memset(now, 0, sizeof *now);
    memset(&state, 0, sizeof state);
    if (driver == INVALID_HANDLE_VALUE) {
        return;
    }
    now->open = TRUE;
    if (DeviceIoControl(driver, VELCORE_DIOC_STATE, NULL, 0, &state, sizeof state, &got,
                        NULL) && got >= VELCORE_STATE_OLD_BYTES) {
        now->version = state.version;
        if (got >= sizeof state) {
            memcpy(now->build, state.build, sizeof now->build - 1);
        }
    }
    CloseHandle(driver);
}

/* ---- what a file is: size, CRC32, SHA-256 and build text ---- */

struct identity {
    BOOL found;
    DWORD size;
    DWORD crc;
    char sha[65];
    char build[64]; /* "VelocityCore 0.1.0 <commit>", or empty */
};

static DWORD crc_table[256];

static void crc_begin(void)
{
    DWORD c;
    int n;
    int k;

    for (n = 0; n < 256; n++) {
        c = (DWORD)n;
        for (k = 0; k < 8; k++) {
            c = c & 1 ? 0xEDB88320ul ^ (c >> 1) : c >> 1;
        }
        crc_table[n] = c;
    }
}

/* SHA-256 as in FIPS 180-4, for comparing with the agent's and Get-FileHash. */
#define ROTATE(x, n) (((x) >> (n)) | ((x) << (32 - (n))))

static const DWORD sha_k[64] = {
    0x428a2f98ul, 0x71374491ul, 0xb5c0fbcful, 0xe9b5dba5ul, 0x3956c25bul, 0x59f111f1ul,
    0x923f82a4ul, 0xab1c5ed5ul, 0xd807aa98ul, 0x12835b01ul, 0x243185beul, 0x550c7dc3ul,
    0x72be5d74ul, 0x80deb1feul, 0x9bdc06a7ul, 0xc19bf174ul, 0xe49b69c1ul, 0xefbe4786ul,
    0x0fc19dc6ul, 0x240ca1ccul, 0x2de92c6ful, 0x4a7484aaul, 0x5cb0a9dcul, 0x76f988daul,
    0x983e5152ul, 0xa831c66dul, 0xb00327c8ul, 0xbf597fc7ul, 0xc6e00bf3ul, 0xd5a79147ul,
    0x06ca6351ul, 0x14292967ul, 0x27b70a85ul, 0x2e1b2138ul, 0x4d2c6dfcul, 0x53380d13ul,
    0x650a7354ul, 0x766a0abbul, 0x81c2c92eul, 0x92722c85ul, 0xa2bfe8a1ul, 0xa81a664bul,
    0xc24b8b70ul, 0xc76c51a3ul, 0xd192e819ul, 0xd6990624ul, 0xf40e3585ul, 0x106aa070ul,
    0x19a4c116ul, 0x1e376c08ul, 0x2748774cul, 0x34b0bcb5ul, 0x391c0cb3ul, 0x4ed8aa4aul,
    0x5b9cca4ful, 0x682e6ff3ul, 0x748f82eeul, 0x78a5636ful, 0x84c87814ul, 0x8cc70208ul,
    0x90befffaul, 0xa4506cebul, 0xbef9a3f7ul, 0xc67178f2ul
};

static void sha_block(DWORD *h, const unsigned char *p)
{
    DWORD w[64];
    DWORD a, b, c, d, e, f, g, k, t1, t2;
    int i;

    for (i = 0; i < 16; i++) {
        w[i] = ((DWORD)p[i * 4] << 24) | ((DWORD)p[i * 4 + 1] << 16) |
               ((DWORD)p[i * 4 + 2] << 8) | p[i * 4 + 3];
    }
    for (i = 16; i < 64; i++) {
        t1 = ROTATE(w[i - 2], 17) ^ ROTATE(w[i - 2], 19) ^ (w[i - 2] >> 10);
        t2 = ROTATE(w[i - 15], 7) ^ ROTATE(w[i - 15], 18) ^ (w[i - 15] >> 3);
        w[i] = t1 + w[i - 7] + t2 + w[i - 16];
    }
    a = h[0]; b = h[1]; c = h[2]; d = h[3]; e = h[4]; f = h[5]; g = h[6]; k = h[7];
    for (i = 0; i < 64; i++) {
        t1 = k + (ROTATE(e, 6) ^ ROTATE(e, 11) ^ ROTATE(e, 25)) + ((e & f) ^ (~e & g)) +
             sha_k[i] + w[i];
        t2 = (ROTATE(a, 2) ^ ROTATE(a, 13) ^ ROTATE(a, 22)) + ((a & b) ^ (a & c) ^ (b & c));
        k = g; g = f; f = e; e = d + t1; d = c; c = b; b = a; a = t1 + t2;
    }
    h[0] += a; h[1] += b; h[2] += c; h[3] += d; h[4] += e; h[5] += f; h[6] += g; h[7] += k;
}

/* Finds "VelocityCore " and takes the printable text after it. */
static void find_build(const unsigned char *bytes, DWORD size, char *build)
{
    static const char mark[] = "VelocityCore ";
    DWORD i;
    DWORD n;

    build[0] = 0;
    for (i = 0; i + sizeof mark - 1 < size; i++) {
        if (memcmp(bytes + i, mark, sizeof mark - 1) == 0 && bytes[i + 13] >= '0' &&
            bytes[i + 13] <= '9') {
            for (n = 0; n < 63 && i + n < size && bytes[i + n] >= ' ' && bytes[i + n] < 127 &&
                        bytes[i + n] != '\''; n++) {
                build[n] = (char)bytes[i + n];
            }
            build[n] = 0;
            return;
        }
    }
}

static void identify(const char *path, struct identity *out)
{
    static const DWORD sha_start[8] = { 0x6a09e667ul, 0xbb67ae85ul, 0x3c6ef372ul, 0xa54ff53aul,
                                        0x510e527ful, 0x9b05688cul, 0x1f83d9abul, 0x5be0cd19ul };
    HANDLE file;
    unsigned char *bytes;
    unsigned char last[128];
    DWORD h[8];
    DWORD got = 0;
    DWORD i;
    DWORD tail;
    DWORD crc = 0xFFFFFFFFul;

    memset(out, 0, sizeof *out);
    file = CreateFile(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    if (file == INVALID_HANDLE_VALUE) {
        return;
    }
    out->size = GetFileSize(file, NULL);
    bytes = out->size < 0x1000000ul ? (unsigned char *)malloc(out->size + 1) : NULL;
    if (!bytes || !ReadFile(file, bytes, out->size, &got, NULL) || got != out->size) {
        free(bytes);
        CloseHandle(file);
        return;
    }
    CloseHandle(file);
    out->found = TRUE;
    crc_begin();
    for (i = 0; i < out->size; i++) {
        crc = crc_table[(crc ^ bytes[i]) & 255] ^ (crc >> 8);
    }
    out->crc = ~crc;
    memcpy(h, sha_start, sizeof h);
    for (i = 0; i + 64 <= out->size; i += 64) {
        sha_block(h, bytes + i);
    }
    tail = out->size - i;
    memset(last, 0, sizeof last);
    memcpy(last, bytes + i, tail);
    last[tail] = 0x80;
    tail = tail < 56 ? 64 : 128;
    last[tail - 4] = (unsigned char)(out->size >> 21);
    last[tail - 3] = (unsigned char)(out->size >> 13);
    last[tail - 2] = (unsigned char)(out->size >> 5);
    last[tail - 1] = (unsigned char)(out->size << 3);
    last[tail - 5] = (unsigned char)(out->size >> 29);
    sha_block(h, last);
    if (tail == 128) {
        sha_block(h, last + 64);
    }
    for (i = 0; i < 8; i++) {
        sprintf(out->sha + i * 8, "%08lX", h[i]);
    }
    find_build(bytes, out->size, out->build);
    free(bytes);
}

static void driver_path(char *path)
{
    GetSystemDirectory(path, MAX_PATH);
    strcat(path, "\\VELCORE.VXD");
}

static BOOL load_config_manager(locate_fn *locate, reenumerate_fn *reenumerate)
{
    HMODULE library = LoadLibrary("CFGMGR32.DLL");

    *locate = (locate_fn)GetProcAddress(library, "CM_Locate_DevNodeA");
    *reenumerate = (reenumerate_fn)GetProcAddress(library, "CM_Reenumerate_DevNode");
    return *locate && *reenumerate;
}

/* ---- what is installed, and what runs ---- */

static BOOL get_text(HKEY root, const char *path, const char *name, char *out);

/* What VCSETUP put in place, kept beside the settings, so that a file changed
 * by hand afterwards shows. */
static void remember_file(const char *path)
{
    struct identity file;
    HKEY key;
    DWORD made;
    char text[32];

    identify(path, &file);
    if (!file.found || RegCreateKeyEx(HKEY_LOCAL_MACHINE, SETTINGS_KEY, 0, NULL, 0,
                                      KEY_ALL_ACCESS, NULL, &key, &made) != 0) {
        return;
    }
    set_text(key, "DriverBuild", file.build);
    set_text(key, "DriverSHA256", file.sha);
    sprintf(text, "%lu", file.size);
    set_text(key, "DriverBytes", text);
    RegCloseKey(key);
}

/*
 * Says which driver Windows runs and which is on disk. Code in memory cannot be
 * hashed against the file, so the loaded driver is named by its build text,
 * which no two builds share. Sets must_restart when they differ.
 */
static void show_state(int devices)
{
    struct loaded now;
    struct identity disk;
    char path[MAX_PATH + 16];
    char put[MAX_PATH];
    char put_sha[MAX_PATH];

    read_loaded(&now);
    driver_path(path);
    identify(path, &disk);
    if (!now.open) {
        say("Loaded driver: none\n");
    } else if (!now.build[0]) {
        say("Loaded driver: %lu.%lu.%lu, a build from before 19 Dec 2026 that does not "
            "say which it is\n", now.version >> 16, (now.version >> 8) & 255, now.version & 255);
    } else {
        say("Loaded driver: %s\n", now.build);
    }
    if (!disk.found) {
        say("Driver file: none (%s)\n", path);
    } else {
        say("Driver file: %s\n  %lu bytes, CRC32 %08lX\n  SHA-256 %s\n  %s\n", path, disk.size,
            disk.crc, disk.sha, disk.build[0] ? disk.build : "no build text in it");
    }
    if (get_text(HKEY_LOCAL_MACHINE, SETTINGS_KEY, "DriverBuild", put) &&
        get_text(HKEY_LOCAL_MACHINE, SETTINGS_KEY, "DriverSHA256", put_sha)) {
        say("Put there by VCSETUP: %s, SHA-256 %s\n", put, put_sha);
        if (disk.found && strcmp(put_sha, disk.sha) != 0) {
            say("The file has been changed since VCSETUP put it there\n");
        }
    }
    if (now.open && disk.found && now.build[0] && strcmp(now.build, disk.build) == 0) {
        say("The loaded driver is the build on disk\n");
    } else if (now.open) {
        say("The loaded driver is NOT the build on disk. Windows loads the file at its "
            "next start\n");
        must_restart = 1;
    } else if (devices > 0 && disk.found) {
        say("Windows has not loaded the driver\n");
    }
}

/* ---- files ---- */

/*
 * Puts a new file in place of an old one so that a failure leaves the old one:
 * the copy is complete before the old file goes. Files from a CD are read-only,
 * and CopyFile keeps that, so it is taken off.
 */
static void waiting_name(const char *to, char *name)
{
    strcpy(name, to);
    strcpy(strrchr(name, '.'), ".NEW");
}

static void remove_file(const char *path)
{
    SetFileAttributes(path, FILE_ATTRIBUTE_NORMAL);
    DeleteFile(path);
}

static BOOL bring_file(const char *from, const char *to)
{
    char name[MAX_PATH + 40];

    waiting_name(to, name);
    remove_file(name);
    if (!CopyFile(from, name, FALSE)) {
        DWORD error = GetLastError();

        remove_file(name); /* a full disk leaves part of it */
        SetLastError(error);
        return FALSE;
    }
    SetFileAttributes(name, FILE_ATTRIBUTE_NORMAL);
    return TRUE;
}

static BOOL place_file(const char *to)
{
    char name[MAX_PATH + 40];

    waiting_name(to, name);
    remove_file(to);
    if (!MoveFile(name, to)) {
        DWORD error = GetLastError();

        remove_file(name);
        SetLastError(error);
        return FALSE;
    }
    return TRUE;
}

/*
 * WININIT.INI tells Windows what to delete at its next start: one NUL= line for
 * each file, all in [rename]. The profile functions see only the first of them
 * and would overwrite what another program has put there, so this works on the
 * text. Adds our line, or takes exactly ours out. FALSE: it was not there.
 */
static BOOL change_delete_order(const char *path, BOOL add)
{
    char ini[MAX_PATH + 16];
    char temporary[MAX_PATH + 16];
    char order[MAX_PATH + 8];
    char short_name[MAX_PATH];
    char line[600];
    FILE *from;
    FILE *to;
    BOOL in_rename = FALSE;
    BOOL added = FALSE;
    BOOL found = FALSE;

    if (!GetShortPathName(path, short_name, sizeof short_name)) {
        return FALSE;
    }
    sprintf(order, "NUL=%s", short_name);
    GetWindowsDirectory(ini, MAX_PATH);
    strcpy(temporary, ini);
    strcat(ini, "\\WININIT.INI");
    strcat(temporary, "\\WININIT.VC");
    WritePrivateProfileString(NULL, NULL, NULL, ini); /* empties Windows' copy */
    from = fopen(ini, "r");
    if (!from && !add) {
        return FALSE;
    }
    to = fopen(temporary, "w");
    if (!to) {
        if (from) {
            fclose(from);
        }
        return FALSE;
    }
    while (from && fgets(line, sizeof line, from)) {
        char text[600];
        char *end;

        strcpy(text, line);
        for (end = text + strlen(text); end > text && (unsigned char)end[-1] <= ' ';) {
            *--end = 0;
        }
        if (text[0] == '[') {
            in_rename = stricmp(text, "[rename]") == 0;
        }
        if (in_rename && stricmp(text, order) == 0) {
            found = TRUE;
            continue;
        }
        fputs(line, to);
        if (text[0] == '[' && in_rename && add && !added) {
            fprintf(to, "%s\n", order);
            added = TRUE;
        }
    }
    if (add && !added) {
        fprintf(to, "[rename]\n%s\n", order);
    }
    if (from) {
        fclose(from);
    }
    if (fclose(to) != 0) {
        remove_file(temporary);
        return FALSE;
    }
    if (add || found) {
        remove_file(ini);
        MoveFile(temporary, ini);
    } else {
        remove_file(temporary);
    }
    return add || found;
}

/* ---- the driver ---- */

/* Windows starts it in its own time. Without this wait, a program run straight
 * after a silent setup would not find it. */
static BOOL wait_until_running(const char *build)
{
    struct loaded now;
    int i;

    for (i = 0; i < 50; i++) {
        read_loaded(&now);
        if (build[0] && strcmp(now.build, build) == 0) {
            return TRUE;
        }
        Sleep(100);
    }
    return FALSE;
}

/*
 * Puts the new file in place. A driver Windows has loaded is left running: the
 * new file loads at the next start, and setup says so. Until 19 Dec 2026 setup
 * stopped the loaded driver and started the new file, and checked only the
 * version number, which two builds of 0.1.0 share
 * (docs/issues/2026-12-19-3dmark03-timer-hardware-not-found.md).
 */
static BOOL update_driver(const char *from)
{
    struct loaded now;
    struct identity file;
    locate_fn locate;
    reenumerate_fn reenumerate;
    char to[MAX_PATH + 16];
    DWORD root = 0;

    read_loaded(&now);
    driver_path(to);
    if (!step("Copy the driver", bring_file(from, to)) ||
        !step("Put it in place", place_file(to))) {
        return FALSE; /* bring_file and place_file leave the old file on failure */
    }
    remember_file(to);
    if (now.open) {
        say("The loaded driver is not changed while Windows runs it\n");
        must_restart = 1;
        return TRUE;
    }
    identify(to, &file);
    if (!step("Find Configuration Manager", load_config_manager(&locate, &reenumerate)) ||
        !step("Start it", locate(&root, NULL, 0) == 0 && reenumerate(root, 0) == 0) ||
        !step("It runs", wait_until_running(file.build))) {
        must_restart = 1;
    }
    return TRUE;
}

/*
 * Writes the entries Windows 98 SE's own wizard writes for a root device, then
 * asks Windows to look for new devices. SetupAPI cannot do this silently on
 * 98 SE: DIF_REGISTERDEVICE renames the device, loses track of it and opens
 * the New Hardware wizard (docs/decisions/2026-12-17-phase0-install.md).
 */
static BOOL add_driver(const char *from)
{
    static const BYTE zero[4] = { 0, 0, 0, 0 };
    static const BYTE capabilities[4] = { 0x14, 0, 0, 0 };
    locate_fn locate;
    reenumerate_fn reenumerate;
    char to[MAX_PATH + 16];
    char driver[MAX_PATH];
    char device[MAX_PATH];
    const char *driver_name;
    struct identity file;
    DWORD root = 0;
    HKEY key;
    BOOL worked;

    if (!step("Find Configuration Manager",
              load_config_manager(&locate, &reenumerate))) {
        return FALSE;
    }
    driver_path(to);
    if (!step("Copy the driver", bring_file(from, to) && place_file(to)) ||
        !step("Create the driver key", create_numbered(CLASS_KEY, &key, driver))) {
        return FALSE;
    }
    worked = set_text(key, "DevLoader", "*CONFIGMG") &&
             set_text(key, "DeviceDriver", "VELCORE.VXD") &&
             set_text(key, "DriverDesc", DEVICE_NAME) &&
             set_text(key, "ProviderName", "VelocityCore") &&
             set_text(key, "MatchingDeviceId", HARDWARE_ID);
    RegCloseKey(key);
    if (!step("Fill the driver key", worked) ||
        !step("Create the device key", create_numbered(DEVICE_KEY, &key, device))) {
        RegDeleteKey(HKEY_LOCAL_MACHINE, driver);
        return FALSE;
    }
    driver_name = driver + strlen(CLASS_KEY) - strlen("System"); /* System\NNNN */
    worked = set_text(key, "Class", "System") &&
             set_text(key, "ClassGUID", "{4d36e97d-e325-11ce-bfc1-08002be10318}") &&
             set_text(key, "Driver", driver_name) &&
             set_text(key, "Mfg", "VelocityCore") &&
             set_text(key, "HardwareID", HARDWARE_ID) &&
             set_text(key, "DeviceDesc", DEVICE_NAME) &&
             RegSetValueEx(key, "ConfigFlags", 0, REG_BINARY, zero, 4) == 0 &&
             RegSetValueEx(key, "Capabilities", 0, REG_BINARY, capabilities, 4) == 0;
    RegCloseKey(key);
    if (!step("Fill the device key", worked)) {
        RegDeleteKey(HKEY_LOCAL_MACHINE, device);
        RegDeleteKey(HKEY_LOCAL_MACHINE, driver);
        return FALSE;
    }
    say("Device %s, driver key %s\n", device, driver_name);
    remember_file(to);
    identify(to, &file);
    if (!step("Start it", locate(&root, NULL, 0) == 0 && reenumerate(root, 0) == 0)) {
        must_restart = 1; /* the entries are complete, so the next start loads it */
    } else if (!step("It runs", wait_until_running(file.build))) {
        must_restart = 1;
    }
    return TRUE;
}

static BOOL install_driver(const char *folder)
{
    char from[MAX_PATH + 16];
    char to[MAX_PATH + 16];
    DWORD ours;
    DWORD theirs;
    int devices = list_devices();

    sprintf(from, "%s\\VELCORE.VXD", folder);
    ours = file_version(from);
    if (!step("Read the version of this driver", ours != 0) || devices < 0) {
        return FALSE;
    }
    if (devices == 0) {
        return add_driver(from);
    }
    driver_path(to);
    theirs = file_version(to);
    say("Installed %lu.%lu.%lu, this is %lu.%lu.%lu\n", theirs >> 16, (theirs >> 8) & 255,
        theirs & 255, ours >> 16, (ours >> 8) & 255, ours & 255);
    if (theirs > ours) {
        say("The newer version stays\n");
        return TRUE;
    }
    if (theirs == ours && same_file(from, to)) {
        say("The driver file is up to date\n");
        return TRUE; /* show_state says whether the loaded one is this */
    }
    if (theirs == ours) {
        say("It is another build of the same version\n");
    }
    return update_driver(from);
}

/* ---- the panel and tools ---- */

static const char *const tools[] = {
    "VCPANEL.EXE", "VCTEST.EXE", "VCTESTD.VXD", "VCSURVEY.EXE", "VCSURVEY.VXD", "VCDEMO.EXE",
    "VCUPDATE.EXE", "VCSETUP.EXE"
};
#define TOOLS ((int)(sizeof tools / sizeof tools[0]))
#define UNINSTALL_KEY "Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\VelocityCore"
#define RUN_KEY "Software\\Microsoft\\Windows\\CurrentVersion\\Run"

static BOOL get_text(HKEY root, const char *path, const char *name, char *out)
{
    HKEY key;
    DWORD bytes = MAX_PATH;
    BOOL worked;

    out[0] = 0;
    if (RegOpenKeyEx(root, path, 0, KEY_READ, &key) != 0) {
        return FALSE;
    }
    worked = RegQueryValueEx(key, name, NULL, NULL, (BYTE *)out, &bytes) == 0 && out[0];
    RegCloseKey(key);
    return worked;
}

static BOOL program_folder(char *path)
{
    if (!get_text(HKEY_LOCAL_MACHINE, "Software\\Microsoft\\Windows\\CurrentVersion",
                  "ProgramFilesDir", path)) {
        strcpy(path, "C:\\Program Files");
    }
    strcat(path, "\\VelocityCore");
    return TRUE;
}

static BOOL shortcut_path(char *path)
{
    if (!get_text(HKEY_CURRENT_USER,
                  "Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Shell Folders",
                  "Programs", path)) {
        return FALSE;
    }
    strcat(path, "\\VelocityCore.lnk");
    return TRUE;
}

static BOOL make_shortcut(const char *target, const char *folder)
{
    char path[MAX_PATH + 24];
    WCHAR wide[MAX_PATH + 24];
    IShellLink *link = NULL;
    IPersistFile *file = NULL;
    BOOL worked = FALSE;

    if (!shortcut_path(path) || CoInitialize(NULL) < 0) {
        return FALSE;
    }
    if (CoCreateInstance(&CLSID_ShellLink, NULL, CLSCTX_INPROC_SERVER, &IID_IShellLink,
                         (void **)&link) >= 0) {
        link->lpVtbl->SetPath(link, target);
        link->lpVtbl->SetWorkingDirectory(link, folder);
        if (link->lpVtbl->QueryInterface(link, &IID_IPersistFile, (void **)&file) >= 0) {
            MultiByteToWideChar(CP_ACP, 0, path, -1, wide, MAX_PATH);
            worked = file->lpVtbl->Save(file, wide, TRUE) >= 0;
            file->lpVtbl->Release(file);
        }
        link->lpVtbl->Release(link);
    }
    CoUninitialize();
    return worked;
}

/* Its file cannot be changed while it runs. */
static BOOL close_panel(void)
{
    HWND panel = FindWindow("VelocityCorePanel", NULL);
    int i;

    if (!panel) {
        return FALSE;
    }
    PostMessage(panel, WM_COMMAND, 108, 0); /* ID_EXIT in vcpanel.c */
    for (i = 0; i < 50 && FindWindow("VelocityCorePanel", NULL); i++) {
        Sleep(100);
    }
    Sleep(300);
    return TRUE;
}

/* VCUPDATE ends itself as soon as it has started this program. */
static void wait_for_updater(void)
{
    int i;

    for (i = 0; i < 100; i++) {
        HANDLE running = OpenMutex(SYNCHRONIZE, FALSE, VC_UPDATE_MUTEX);

        if (!running) {
            break;
        }
        CloseHandle(running);
        Sleep(100);
    }
    if (i) {
        Sleep(300);
    }
}

static BOOL install_tools(const char *folder)
{
    char to[MAX_PATH + 24];
    char from[MAX_PATH + 24];
    char target[MAX_PATH + 24];
    char text[MAX_PATH + 40];
    BOOL worked = TRUE;
    BOOL was_open;
    HKEY key;
    DWORD made;
    int i;

    program_folder(to);
    sprintf(from, "%s\\VCPANEL.EXE", folder);
    sprintf(target, "%s\\VCPANEL.EXE", to);
    if (GetFileAttributes(from) == 0xFFFFFFFFul) {
        say("No panel here to install\n");
        return TRUE;
    }
    if (file_version(target) > file_version(from)) {
        say("The newer panel stays\n");
        return TRUE;
    }
    if (stricmp(to, folder) == 0) {
        return TRUE; /* run from where it is installed */
    }
    was_open = close_panel();
    wait_for_updater();
    CreateDirectory(to, NULL);
    for (i = 0; i < TOOLS; i++) {
        sprintf(from, "%s\\%s", folder, tools[i]);
        sprintf(text, "%s\\%s", to, tools[i]);
        if (GetFileAttributes(from) != 0xFFFFFFFFul && 
            !(bring_file(from, text) && place_file(text))) {
            say("Copy %s: FAILED, error %lu\n", tools[i], GetLastError());
            worked = FALSE;
        }
    }
    step("Copy the panel and tools", worked);
    /* A removal may have left Windows an order to delete the old setup program
     * at its next start, which would now hit the new one. */
    sprintf(text, "%s\\VCSETUP.EXE", to);
    if (change_delete_order(text, FALSE)) {
        say("An old order to delete the setup program was withdrawn\n");
    }
    step("Add it to the Start menu", make_shortcut(target, to));
    if (RegCreateKeyEx(HKEY_LOCAL_MACHINE, UNINSTALL_KEY, 0, NULL, 0, KEY_ALL_ACCESS, NULL,
                       &key, &made) == 0) {
        sprintf(text, "\"%s\\VCSETUP.EXE\" /uninstall", to);
        set_text(key, "DisplayName", "VelocityCore " VC_VERSION_STRING);
        set_text(key, "DisplayVersion", VC_VERSION_STRING);
        set_text(key, "UninstallString", text);
        RegCloseKey(key);
    }
    if (was_open) {
        sprintf(text, "\"%s\" /tray", target);
        WinExec(text, SW_HIDE);
    }
    return worked;
}

static void remove_tools(void)
{
    char at[MAX_PATH + 24];
    char file[MAX_PATH + 40];
    char self[MAX_PATH];
    HKEY key;
    int i;

    close_panel();
    program_folder(at);
    GetModuleFileName(NULL, self, sizeof self);
    for (i = 0; i < TOOLS; i++) {
        sprintf(file, "%s\\%s", at, tools[i]);
        if (stricmp(file, self) != 0) {
            remove_file(file);
        }
    }
    {
        static const char *const written[] = { "VCTEST.TXT", "VCSURVEY.TXT", "VCREPORT.TXT",
                                               "VCDEMO.TXT", "VCUPDATE.LOG" };

        for (i = 0; i < 5; i++) {
            sprintf(file, "%s\\%s", at, written[i]);
            DeleteFile(file);
        }
    }
    if (shortcut_path(file)) {
        DeleteFile(file);
    }
    RegDeleteKey(HKEY_LOCAL_MACHINE, UNINSTALL_KEY);
    RegDeleteKey(HKEY_LOCAL_MACHINE, SETTINGS_KEY);
    if (RegOpenKeyEx(HKEY_LOCAL_MACHINE, RUN_KEY, 0, KEY_ALL_ACCESS, &key) == 0) {
        RegDeleteValue(key, "VelocityCore");
        RegCloseKey(key);
    }
    sprintf(file, "%s\\VCSETUP.EXE", at);
    if (stricmp(file, self) == 0) {
        /* A running program cannot delete itself. Windows does it at the next
         * start, which is no reason to ask for one. */
        change_delete_order(file, TRUE);
    } else {
        sprintf(file, "%s\\VCSETUP.LOG", at);
        DeleteFile(file);
        RemoveDirectory(at);
    }
    say("Panel and tools removed\n");
}

/* ---- with a person ---- */

static BOOL panel_missing(const char *folder)
{
    char ours[MAX_PATH + 24];
    char theirs[MAX_PATH + 24];

    sprintf(ours, "%s\\VCPANEL.EXE", folder);
    program_folder(theirs);
    strcat(theirs, "\\VCPANEL.EXE");
    return file_version(ours) > file_version(theirs);
}

static const char *choose(const char *folder)
{
    char to[MAX_PATH + 16];
    char from[MAX_PATH + 16];
    char text[200];
    DWORD theirs;
    DWORD ours;

    driver_path(to);
    sprintf(from, "%s\\VELCORE.VXD", folder);
    ours = file_version(from);
    theirs = list_devices() > 0 ? file_version(to) : 0;
    if (ours && theirs < ours) {
        sprintf(text, theirs ? "Update VelocityCore to version %s?"
                             : "Install VelocityCore %s?\n\nIt lets programs written for it "
                               "use the processor cores Windows leaves idle.",
                VC_VERSION_STRING);
        return MessageBox(NULL, text, "VelocityCore setup", MB_YESNO | MB_ICONQUESTION) ==
                       IDYES ? "/install" : "";
    }
    if (ours && theirs == ours && !same_file(from, to)) {
        sprintf(text, "Another build of VelocityCore %s is installed. Replace it with this one?",
                VC_VERSION_STRING);
        return MessageBox(NULL, text, "VelocityCore setup", MB_YESNO | MB_ICONQUESTION) ==
                       IDYES ? "/install" : "";
    }
    if (theirs && panel_missing(folder)) { /* another product brought the driver */
        return MessageBox(NULL, "The VelocityCore driver is installed. Add its control panel and "
                          "test programs?", "VelocityCore setup", MB_YESNO | MB_ICONQUESTION) ==
                       IDYES ? "/install" : "";
    }
    if (!theirs) {
        MessageBox(NULL, "VELCORE.VXD is not beside this program.", "VelocityCore setup",
                   MB_ICONSTOP);
        return "";
    }
    return MessageBox(NULL, "VelocityCore is installed, and this is not a newer version.\n\n"
                      "Remove it from this computer?", "VelocityCore setup",
                      MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2) == IDYES ? "/remove" : "";
}

static BOOL remove_driver(void)
{
    HDEVINFO list = get_class(&system_class, NULL, NULL, 0);
    SP_DEVINFO_DATA device;
    SP_REMOVEDEVICE_PARAMS remove;
    DWORD index = 0;
    char file[MAX_PATH + 16];
    BOOL worked = TRUE;
    int count = 0;

    if (!step("Open the System class", list != INVALID_HANDLE_VALUE)) {
        return FALSE;
    }
    while (next_device(list, &index, &device)) {
        memset(&remove, 0, sizeof remove);
        remove.ClassInstallHeader.cbSize = sizeof remove.ClassInstallHeader;
        remove.ClassInstallHeader.InstallFunction = DIF_REMOVE;
        remove.Scope = DI_REMOVEDEVICE_GLOBAL;
        worked &= step("Prepare to remove the device",
                       set_class_params(list, &device, &remove.ClassInstallHeader,
                                        sizeof remove));
        worked &= step("Remove the device", call_class(DIF_REMOVE, list, &device));
        note_restart(list, &device);
        count++;
    }
    say("Devices removed: %d\n", count);
    destroy_list(list);
    /* Windows leaves the file. A program that loads the driver by name would
     * then get this old copy, not its own. */
    GetSystemDirectory(file, MAX_PATH);
    strcat(file, "\\VELCORE.VXD");
    if (worked && GetFileAttributes(file) != 0xFFFFFFFFul) {
        SetFileAttributes(file, FILE_ATTRIBUTE_NORMAL);
        worked &= step("Delete the driver file", DeleteFile(file));
    }
    return worked;
}

int main(int argc, char **argv)
{
    char folder[MAX_PATH];
    const char *action = argc > 1 ? argv[1] : "";
    char *name;
    BOOL worked = FALSE;
    BOOL person = FALSE;

    GetModuleFileName(NULL, folder, sizeof folder);
    name = strrchr(folder, '\\');
    if (name) {
        *name = 0;
    }
    SetCurrentDirectory(folder);
    sprintf(record_path, "%s\\VCSETUP.LOG", folder);
    record = fopen(record_path, "w");
    if (!record) { /* run from a CD */
        GetTempPath(MAX_PATH, record_path);
        strcat(record_path, "VCSETUP.LOG");
        record = fopen(record_path, "w");
    }
    say("VCSETUP " VC_VERSION_STRING " %s\n", action);
    if (load_setupapi()) {
        if (!action[0]) {
            person = TRUE;
            action = choose(folder);
            if (!action[0]) {
                end_record();
                return 0;
            }
        } else if (stricmp(action, "/uninstall") == 0) { /* from Control Panel */
            person = TRUE;
            if (MessageBox(NULL, "Remove VelocityCore from this computer?",
                           "VelocityCore setup", MB_YESNO | MB_ICONQUESTION) != IDYES) {
                end_record();
                return 0;
            }
            action = "/remove";
        } else if (stricmp(action, "/update") == 0) {
            person = TRUE;
            action = "/install";
        }
        if (stricmp(action, "/install") == 0) {
            worked = install_driver(folder) && install_tools(folder);
            show_state(1);
        } else if (stricmp(action, "/driver") == 0) {
            worked = install_driver(folder);
            show_state(1);
        } else if (stricmp(action, "/remove") == 0) {
            /* The tools last: they have the way to try again. */
            worked = remove_driver();
            if (worked) {
                remove_tools();
            }
        } else if (stricmp(action, "/list") == 0) {
            int devices = list_devices();

            worked = devices >= 0;
            show_state(devices);
        } else {
            say("Use /install, /update, /driver, /remove or /list\n");
        }
    }
    say("Result: %s\n", worked ? "done" : "failed");
    end_record();
    if (person) {
        char trouble[MAX_PATH + 80];

        sprintf(trouble, "It did not work. %s says why.",
                record_path[0] ? record_path : "Nothing");
        MessageBox(NULL, !worked ? trouble
                   : must_restart ? "Done. Please restart Windows to finish."
                   : stricmp(action, "/remove") == 0 ? "VelocityCore was removed."
                   : "Done. VelocityCore is in the Start menu, under Programs.",
                   "VelocityCore setup", worked ? MB_ICONINFORMATION : MB_ICONSTOP);
    }
    return !worked ? 1 : must_restart ? 3 : 0;
}
