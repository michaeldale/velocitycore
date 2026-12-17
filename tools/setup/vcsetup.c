/*
 * VCSETUP.EXE: installs, updates or removes VelocityCore without the wizard.
 *   VCSETUP            asks what to do
 *   VCSETUP /install   installs, or updates an older version. Leaves a newer one
 *   VCSETUP /driver    the same, the driver only, for other products' setups
 *   VCSETUP /remove
 *   VCSETUP /list      shows the installed VelocityCore devices
 * With an option it shows no window. Writes VCSETUP.LOG beside the program, or
 * in the temporary folder if it cannot.
 * Exit code: 0 done, 1 failed, 3 done but Windows must restart.
 *
 * SETUPAPI.DLL is loaded by hand: Windows 95 may not have these functions.
 */
#define INITGUID
#include <windows.h>
#include <setupapi.h>
#include <shlobj.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "velocitycore/build.h"
#include "velocitycore/panel.h"
#include "velocitycore/phase0.h"

#define HARDWARE_ID "ROOT\\VELCORE"
#define DEVICE_NAME "VelocityCore multi-core driver"
#define CLASS_KEY "System\\CurrentControlSet\\Services\\Class\\System"
#define DEVICE_KEY "Enum\\ROOT\\SYSTEM"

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

static DWORD running_version(void)
{
    struct velcore_state state;
    DWORD got = 0;
    HANDLE driver = CreateFile("\\\\.\\VELCORE", 0, 0, NULL, 0, 0, NULL);

    memset(&state, 0, sizeof state);
    if (driver != INVALID_HANDLE_VALUE) {
        DeviceIoControl(driver, VELCORE_DIOC_STATE, NULL, 0, &state, sizeof state, &got, NULL);
        CloseHandle(driver);
    }
    return state.version;
}

/* Programs and drivers that use the driver now. */
static DWORD users(void)
{
    struct vc_status status;
    DWORD got = 0;
    HANDLE driver = CreateFile("\\\\.\\VELCORE", 0, 0, NULL, 0, 0, NULL);

    memset(&status, 0, sizeof status);
    if (driver != INVALID_HANDLE_VALUE) {
        DeviceIoControl(driver, VC_DIOC_STATUS, NULL, 0, &status, sizeof status, &got, NULL);
        CloseHandle(driver);
    }
    return status.clients;
}

static void driver_path(char *path)
{
    GetSystemDirectory(path, MAX_PATH);
    strcat(path, "\\VELCORE.VXD");
}

static reenumerate_fn may_remove; /* the same arguments */
static reenumerate_fn remove_node;

static BOOL load_config_manager(locate_fn *locate, reenumerate_fn *reenumerate)
{
    HMODULE library = LoadLibrary("CFGMGR32.DLL");

    *locate = (locate_fn)GetProcAddress(library, "CM_Locate_DevNodeA");
    *reenumerate = (reenumerate_fn)GetProcAddress(library, "CM_Reenumerate_DevNode");
    may_remove = (reenumerate_fn)GetProcAddress(library, "CM_Query_Remove_SubTree");
    remove_node = (reenumerate_fn)GetProcAddress(library, "CM_Remove_SubTree");
    return *locate && *reenumerate;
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
static BOOL wait_until_running(DWORD version)
{
    int i;

    for (i = 0; i < 50 && running_version() != version; i++) {
        Sleep(100);
    }
    return running_version() == version;
}

/*
 * Takes the device out of use, changes the file and puts it back. If a program
 * uses the driver, only the file is changed, and Windows has to restart.
 */
static BOOL update_driver(const char *from, DWORD version)
{
    HDEVINFO list = get_class(&system_class, NULL, NULL, 0);
    SP_DEVINFO_DATA device;
    DWORD index = 0;
    DWORD root = 0;
    locate_fn locate;
    reenumerate_fn reenumerate;
    char to[MAX_PATH + 16];
    BOOL placed;
    BOOL stopped = FALSE;
    DWORD before = running_version();

    if (!step("Find Configuration Manager",
              load_config_manager(&locate, &reenumerate))) {
        return FALSE;
    }
    driver_path(to);
    if (!step("Copy the driver", bring_file(from, to))) {
        return FALSE; /* nothing has been touched */
    }
    if (!may_remove || !remove_node) {
        say("Windows cannot stop the driver here\n");
    }
    if (users()) {
        say("A program is using the driver, so it is not stopped\n");
        may_remove = NULL;
    }
    while (may_remove && remove_node && list != INVALID_HANDLE_VALUE &&
           next_device(list, &index, &device)) {
        DWORD answer = may_remove(device.DevInst, 0);

        if (answer == 0) {
            answer = remove_node(device.DevInst, 0);
        }
        say("Stop the old driver: %s (%lu)\n", answer ? "refused" : "ok", answer);
        stopped = stopped || answer == 0;
    }
    if (list != INVALID_HANDLE_VALUE) {
        destroy_list(list);
    }
    placed = step("Put it in place", place_file(to));
    /* Also after a failure, or the driver would stay stopped. */
    step("Start it", locate(&root, NULL, 0) == 0 && reenumerate(root, 0) == 0);
    if (!placed) {
        return FALSE;
    }
    /* With the same number, the number does not tell which one runs. */
    if (!wait_until_running(version) || (before == version && !stopped)) {
        say("The old version runs until Windows restarts\n");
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
    if (!step("Start it", locate(&root, NULL, 0) == 0 && reenumerate(root, 0) == 0)) {
        must_restart = 1; /* the entries are complete, so the next start loads it */
    } else if (!step("It runs", wait_until_running(file_version(from)))) {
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
        DWORD running = running_version();

        say("The driver is up to date\n");
        if (running && running != ours) { /* after an update that could not stop it */
            say("The old version runs until Windows restarts\n");
            must_restart = 1;
        }
        return TRUE;
    }
    if (theirs == ours) {
        say("It is another build of the same version\n");
    }
    return update_driver(from, ours);
}

/* ---- the panel and tools ---- */

static const char *const tools[] = {
    "VCPANEL.EXE", "VCTEST.EXE", "VCTESTD.VXD", "VCSURVEY.EXE", "VCSURVEY.VXD", "VCDEMO.EXE",
    "VCSETUP.EXE"
};
#define TOOLS ((int)(sizeof tools / sizeof tools[0]))
#define UNINSTALL_KEY "Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\VelocityCore"
#define SETTINGS_KEY "Software\\VelocityCore"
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
                                               "VCDEMO.TXT" };

        for (i = 0; i < 4; i++) {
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
        }
        if (stricmp(action, "/install") == 0) {
            worked = install_driver(folder) && install_tools(folder);
        } else if (stricmp(action, "/driver") == 0) {
            worked = install_driver(folder);
        } else if (stricmp(action, "/remove") == 0) {
            /* The tools last: they have the way to try again. */
            worked = remove_driver();
            if (worked) {
                remove_tools();
            }
        } else if (stricmp(action, "/list") == 0) {
            worked = list_devices() >= 0;
        } else {
            say("Use /install, /driver, /remove or /list\n");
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
