/*
 * VCSETUP.EXE: installs or removes the VelocityCore device without the wizard.
 *   VCSETUP /install   uses VELCORE.INF beside the program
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

static const GUID system_class = {
    0x4d36e97dL, 0xe325, 0x11ce, { 0xbf, 0xc1, 0x08, 0x00, 0x2b, 0xe1, 0x03, 0x18 }
};

typedef HDEVINFO (WINAPI *create_list_fn)(const GUID *, HWND);
typedef HDEVINFO (WINAPI *get_class_fn)(const GUID *, PCSTR, HWND, DWORD);
typedef BOOL (WINAPI *create_device_fn)(HDEVINFO, PCSTR, const GUID *, PCSTR, HWND,
                                        DWORD, PSP_DEVINFO_DATA);
typedef BOOL (WINAPI *enum_device_fn)(HDEVINFO, DWORD, PSP_DEVINFO_DATA);
typedef BOOL (WINAPI *set_property_fn)(HDEVINFO, PSP_DEVINFO_DATA, DWORD,
                                       const BYTE *, DWORD);
typedef BOOL (WINAPI *get_property_fn)(HDEVINFO, PSP_DEVINFO_DATA, DWORD, PDWORD,
                                       PBYTE, DWORD, PDWORD);
typedef BOOL (WINAPI *call_class_fn)(UINT, HDEVINFO, PSP_DEVINFO_DATA);
typedef BOOL (WINAPI *get_params_fn)(HDEVINFO, PSP_DEVINFO_DATA,
                                     PSP_DEVINSTALL_PARAMS_A);
typedef BOOL (WINAPI *build_drivers_fn)(HDEVINFO, PSP_DEVINFO_DATA, DWORD);
typedef BOOL (WINAPI *enum_driver_fn)(HDEVINFO, PSP_DEVINFO_DATA, DWORD, DWORD,
                                      PSP_DRVINFO_DATA_A);
typedef BOOL (WINAPI *set_driver_fn)(HDEVINFO, PSP_DEVINFO_DATA, PSP_DRVINFO_DATA_A);
typedef BOOL (WINAPI *set_class_params_fn)(HDEVINFO, PSP_DEVINFO_DATA,
                                           PSP_CLASSINSTALL_HEADER, DWORD);
typedef BOOL (WINAPI *destroy_list_fn)(HDEVINFO);

static create_list_fn create_list;
static get_class_fn get_class;
static create_device_fn create_device;
static enum_device_fn enum_device;
static set_property_fn set_property;
static get_property_fn get_property;
static call_class_fn call_class;
static get_params_fn get_params;
static get_params_fn set_params;
static build_drivers_fn build_drivers;
static enum_driver_fn enum_driver;
static set_driver_fn set_driver;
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
    LOAD(create_list, create_list_fn, "SetupDiCreateDeviceInfoList");
    LOAD(get_class, get_class_fn, "SetupDiGetClassDevsA");
    LOAD(create_device, create_device_fn, "SetupDiCreateDeviceInfoA");
    LOAD(enum_device, enum_device_fn, "SetupDiEnumDeviceInfo");
    LOAD(set_property, set_property_fn, "SetupDiSetDeviceRegistryPropertyA");
    LOAD(get_property, get_property_fn, "SetupDiGetDeviceRegistryPropertyA");
    LOAD(call_class, call_class_fn, "SetupDiCallClassInstaller");
    LOAD(get_params, get_params_fn, "SetupDiGetDeviceInstallParamsA");
    LOAD(set_params, get_params_fn, "SetupDiSetDeviceInstallParamsA");
    LOAD(build_drivers, build_drivers_fn, "SetupDiBuildDriverInfoList");
    LOAD(enum_driver, enum_driver_fn, "SetupDiEnumDriverInfoA");
    LOAD(set_driver, set_driver_fn, "SetupDiSetSelectedDriverA");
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

static BOOL install(const char *inf)
{
    static const char ids[] = HARDWARE_ID "\0";
    HDEVINFO list;
    SP_DEVINFO_DATA device;
    SP_DEVINSTALL_PARAMS_A params;
    SP_DRVINFO_DATA_A driver;
    BOOL worked;

    if (list_devices() > 0) {
        say("Already installed. Update it through Device Manager.\n");
        return FALSE;
    }
    /*
     * The full name is given because Windows 98 SE fails DICD_GENERATE_ID with
     * ERROR_INVALID_DATA. One device is all there can be, so 0000 is enough.
     */
    list = create_list(&system_class, NULL);
    if (!step("Create the device list", list != INVALID_HANDLE_VALUE)) {
        return FALSE;
    }
    device.cbSize = sizeof device;
    worked = step("Create the device",
                  create_device(list, HARDWARE_ID "\\0000", &system_class,
                                "VelocityCore multi-core driver", NULL, 0,
                                &device)) &&
             step("Set its hardware ID",
                  set_property(list, &device, SPDRP_HARDWAREID, (const BYTE *)ids,
                               sizeof ids)) &&
             step("Register it", call_class(DIF_REGISTERDEVICE, list, &device));
    if (worked) {
        memset(&params, 0, sizeof params);
        params.cbSize = sizeof params;
        worked = step("Read the install settings", get_params(list, &device, &params));
    }
    if (worked) {
        params.Flags |= DI_ENUMSINGLEINF | DI_QUIETINSTALL;
        strcpy(params.DriverPath, inf);
        memset(&driver, 0, sizeof driver);
        driver.cbSize = sizeof driver;
        worked = step("Name the INF", set_params(list, &device, &params)) &&
                 step("Read the INF",
                      build_drivers(list, &device, SPDIT_COMPATDRIVER)) &&
                 step("Find the driver in it",
                      enum_driver(list, &device, SPDIT_COMPATDRIVER, 0, &driver)) &&
                 step("Choose it", set_driver(list, &device, &driver)) &&
                 step("Install it", call_class(DIF_INSTALLDEVICE, list, &device));
        note_restart(list, &device);
        if (!worked) {
            /* Do not leave a half-made device behind. */
            step("Undo", call_class(DIF_REMOVE, list, &device));
        }
    }
    destroy_list(list);
    return worked;
}

static BOOL remove_all(void)
{
    HDEVINFO list = get_class(&system_class, NULL, NULL, 0);
    SP_DEVINFO_DATA device;
    SP_REMOVEDEVICE_PARAMS remove;
    DWORD index = 0;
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
    return worked && count > 0;
}

int main(int argc, char **argv)
{
    char folder[MAX_PATH];
    char inf[MAX_PATH + 16];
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
    sprintf(inf, "%s\\VELCORE.INF", folder);
    if (load_setupapi()) {
        if (stricmp(action, "/install") == 0) {
            worked = install(inf);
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
