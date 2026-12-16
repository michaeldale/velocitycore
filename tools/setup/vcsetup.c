/*
 * VCSETUP.EXE: installs or removes the VelocityCore device without the wizard.
 *   VCSETUP /install   uses VELCORE.VXD beside the program
 *   VCSETUP /remove
 *   VCSETUP /list      shows the installed VelocityCore devices
 * Never shows a window of its own. Writes VCSETUP.LOG beside the program.
 * Exit code: 0 done, 1 failed, 3 done but Windows must restart.
 *
 * SETUPAPI.DLL is loaded by hand: Windows 95 may not have these functions.
 */
#include <windows.h>
#include <setupapi.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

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

static FILE *record;
static int must_restart;

static void say(const char *format, ...)
{
    va_list arguments;

    va_start(arguments, format);
    vfprintf(record, format, arguments);
    va_end(arguments);
    fflush(record);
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

/*
 * Writes the entries Windows 98 SE's own wizard writes for a root device, then
 * asks Windows to look for new devices. SetupAPI cannot do this silently on
 * 98 SE: DIF_REGISTERDEVICE renames the device, loses track of it and opens
 * the New Hardware wizard (docs/decisions/2026-12-17-phase0-install.md).
 */
static BOOL install(const char *folder)
{
    static const BYTE zero[4] = { 0, 0, 0, 0 };
    static const BYTE capabilities[4] = { 0x14, 0, 0, 0 };
    HMODULE library = LoadLibrary("CFGMGR32.DLL");
    locate_fn locate = (locate_fn)GetProcAddress(library, "CM_Locate_DevNodeA");
    reenumerate_fn reenumerate =
        (reenumerate_fn)GetProcAddress(library, "CM_Reenumerate_DevNode");
    char from[MAX_PATH + 16];
    char to[MAX_PATH + 16];
    char driver[MAX_PATH];
    char device[MAX_PATH];
    const char *driver_name;
    DWORD root = 0;
    HKEY key;
    BOOL worked;

    if (list_devices() != 0) {
        say("Already installed. Update it through Device Manager.\n");
        return FALSE;
    }
    if (!step("Find Configuration Manager", locate && reenumerate)) {
        return FALSE;
    }
    sprintf(from, "%s\\VELCORE.VXD", folder);
    GetSystemDirectory(to, MAX_PATH);
    strcat(to, "\\VELCORE.VXD");
    if (!step("Copy the driver", CopyFile(from, to, FALSE)) ||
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
    }
    return TRUE;
}

static BOOL remove_all(void)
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
    if (GetFileAttributes(file) != 0xFFFFFFFFul) {
        worked &= step("Delete the driver file", DeleteFile(file));
    }
    return worked && count > 0;
}

int main(int argc, char **argv)
{
    char folder[MAX_PATH];
    const char *action = argc > 1 ? argv[1] : "";
    char *name;
    BOOL worked = FALSE;

    GetModuleFileName(NULL, folder, sizeof folder);
    name = strrchr(folder, '\\');
    if (name) {
        *name = 0;
    }
    SetCurrentDirectory(folder);
    record = fopen("VCSETUP.LOG", "w");
    if (!record) {
        return 1;
    }
    say("VCSETUP %s\n", action);
    if (load_setupapi()) {
        if (stricmp(action, "/install") == 0) {
            worked = install(folder);
        } else if (stricmp(action, "/remove") == 0) {
            worked = remove_all();
        } else if (stricmp(action, "/list") == 0) {
            worked = list_devices() >= 0;
        } else {
            say("Use /install, /remove or /list\n");
        }
    }
    say("Result: %s\n", worked ? "done" : "failed");
    fclose(record);
    return !worked ? 1 : must_restart ? 3 : 0;
}
