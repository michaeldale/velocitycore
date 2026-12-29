/*
 * VCPANEL.EXE: shows the cores VelocityCore found and their load, changes the
 * settings, runs the test and saves a report for a tester to send.
 *   VCPANEL         opens the window
 *   VCPANEL /tray   only the taskbar icon
 *   VCPANEL /report writes VCREPORT.TXT and ends, showing nothing
 *
 * It must cost almost nothing. It looks once a second, asks the driver for one
 * small block, and redraws only what has changed. With the window closed that
 * is the icon alone. It starts no cores by looking.
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shellapi.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "velocitycore/build.h"
#include "velocitycore/panel.h"
#include "velocitycore/phase1.h"

#define WINDOW_CLASS "VelocityCorePanel"
#define TITLE "VelocityCore"
#define RUN_KEY "Software\\Microsoft\\Windows\\CurrentVersion\\Run"
#define RUN_NAME "VelocityCore"
#define TRAY_MESSAGE (WM_USER + 1)
#define TIMER 1
#define MAX_BARS (VC_MAX_WORKERS + 1)
#define NO_LOAD 0xFFFFFFFFul

#define ID_USE 100
#define ID_WORKERS 101
#define ID_THREADS 102
#define ID_TRAY 103
#define ID_APPLY 104
#define ID_TEST 105
#define ID_REPORT 106
#define ID_OPEN 107
#define ID_EXIT 108
#define ID_UPDATE 109
#define ID_SEND 110

#define WIDTH 430
#define LEFT 12
#define BAND 66 /* white, with the logo */
#define BAR_TOP (BAND + 76)
#define BAR_STEP 18
#define BAR_LEFT 200
#define BAR_WIDTH 150

static HWND window;
static HFONT font;
static HBITMAP logo;
static HANDLE driver = INVALID_HANDLE_VALUE;
static struct vc_status status;
static int have_status;
static vc_u32 load[MAX_BARS]; /* 0 to 100, core 0 first. NO_LOAD: not known */
static vc_u32 shown[MAX_BARS];
static vc_u32 bars;
static vc_u32 last_busy[VC_MAX_WORKERS][2];
static DWORD last_tick;
static char head[3][160];
static char shown_head[3][160];
static HKEY performance;
static HICON icon;
static int icon_on;
static int icon_wanted;
static HANDLE test;
static char folder[MAX_PATH];
static UINT taskbar_made;

static const char *reason_text(vc_u32 reason)
{
    static const char *const text[] = {
        "Ready", "The processor is too old", "There is only one processor core",
        "The BIOS uses x2APIC mode, which is not supported",
        "The local APIC could not be switched on", "Out of memory",
        "The other cores did not answer", "A core could not be parked", "Busy",
        "Ready. No program is using it", "Switched off",
        "The cores are in use by GLSMP, smp.vxd, APEMU or w9xSMP", "Going to sleep"
    };

    return reason < sizeof text / sizeof text[0] ? text[reason] : "Unknown problem";
}

static const char *kind_text(vc_u32 kind)
{
    return kind == VC_KIND_CORE ? "core"
           : kind == VC_KIND_THREAD ? "hyperthread" : "hyperthread of core 0";
}

/* ---- looking ---- */

static DWORD ask(DWORD code, void *out, DWORD bytes)
{
    DWORD got = 0;

    return DeviceIoControl(driver, code, NULL, 0, out, bytes, &got, NULL) ? 0 : GetLastError();
}

/* Opens the driver only while asking, so that Device Manager can remove it. */
static int look(void)
{
    have_status = 0;
    driver = CreateFile("\\\\.\\VELCORE", 0, 0, NULL, 0, 0, NULL);
    if (driver != INVALID_HANDLE_VALUE) {
        memset(&status, 0, sizeof status);
        have_status = ask(VC_DIOC_STATUS, &status, sizeof status) == 0 &&
                      status.bytes >= VC_STATUS_V1;
        CloseHandle(driver);
        driver = INVALID_HANDLE_VALUE;
    }
    return have_status;
}

/* Windows 9x measures its processor itself, once it is asked to start. */
static void start_windows_counter(void)
{
    HKEY key;
    DWORD value;
    DWORD bytes = sizeof value;

    if (RegOpenKeyEx(HKEY_DYN_DATA, "PerfStats\\StartStat", 0, KEY_READ, &key) == 0) {
        RegQueryValueEx(key, "KERNEL\\CPUUsage", NULL, NULL, (BYTE *)&value, &bytes);
        RegCloseKey(key);
    }
    if (RegOpenKeyEx(HKEY_DYN_DATA, "PerfStats\\StatData", 0, KEY_READ, &performance) != 0) {
        performance = NULL;
    }
}

static void stop_windows_counter(void)
{
    HKEY key;
    DWORD value;
    DWORD bytes = sizeof value;

    if (performance) {
        RegCloseKey(performance);
    }
    if (RegOpenKeyEx(HKEY_DYN_DATA, "PerfStats\\StopStat", 0, KEY_READ, &key) == 0) {
        RegQueryValueEx(key, "KERNEL\\CPUUsage", NULL, NULL, (BYTE *)&value, &bytes);
        RegCloseKey(key);
    }
}

static vc_u32 windows_load(void)
{
    DWORD value = 0;
    DWORD bytes = sizeof value;

    if (!performance || RegQueryValueEx(performance, "KERNEL\\CPUUsage", NULL, NULL,
                                        (BYTE *)&value, &bytes) != 0) {
        return NO_LOAD;
    }
    return value > 100 ? 100 : value;
}

static void measure(void)
{
    DWORD tick = GetTickCount();
    double passed = (double)(tick - last_tick) * 1000.0;
    vc_u32 i;

    look();
    load[0] = windows_load();
    bars = 1;
    for (i = 0; have_status && i < status.available && i < VC_MAX_WORKERS; i++) {
        double busy = ((double)status.worker[i].busy_high - last_busy[i][1]) * 4294967296.0 +
                      (double)status.worker[i].busy_low - last_busy[i][0];

        last_busy[i][0] = status.worker[i].busy_low;
        last_busy[i][1] = status.worker[i].busy_high;
        busy = status.cycles_per_us && passed > 0 ? busy / status.cycles_per_us / passed : 0;
        load[bars++] = !status.running ? 0
                       : busy <= 0 ? 0 : busy >= 1 ? 100 : (vc_u32)(busy * 100 + 0.5);
    }
    last_tick = tick;

    if (!have_status) {
        strcpy(head[0], "The driver is not installed, not running, or another version");
        strcpy(head[1], "");
        strcpy(head[2], "");
        return;
    }
    sprintf(head[0], "%s. Driver %lu.%lu.%lu", reason_text(status.reason),
            status.driver_version >> 16, (status.driver_version >> 8) & 255,
            status.driver_version & 255);
    if (status.off && status.running) {
        strcpy(head[1], "Switched off, but a program still uses the extra cores");
    } else if (status.off) {
        strcpy(head[1], "Windows uses one core. The others are left alone");
    } else if (status.running) {
        sprintf(head[1], "%lu extra core%s running, %lu program%s or driver%s connected",
                status.running, status.running == 1 ? "" : "s", status.clients,
                status.clients == 1 ? "" : "s", status.clients == 1 ? "" : "s");
    } else if (status.reason == VELCORE_OTHER_DRIVER) {
        strcpy(head[1], "VelocityCore leaves them alone, and programs use core 0 only");
    } else {
        sprintf(head[1], "%lu extra core%s found, asleep until a program needs %s",
                status.available, status.available == 1 ? "" : "s",
                status.available == 1 ? "it" : "them");
    }
    sprintf(head[2], "Core 0:%s%s%s. Extra cores:%s%s%s%s%s",
            status.core0_features & VC_NEED_MMX ? " MMX" : "",
            status.core0_features & VC_NEED_SSE ? " SSE" : "",
            status.core0_features & VC_NEED_SSE2 ? " SSE2" : "",
            status.worker[0].features & VC_NEED_MMX ? " MMX" : "",
            status.worker[0].features & VC_NEED_SSE ? " SSE" : "",
            status.worker[0].features & VC_NEED_SSE2 ? " SSE2" : "",
            status.running ? (status.mwait ? ", sleep with MWAIT" : ", sleep with HLT")
                           : " known when they run",
            status.left_out ? ", hyperthreads not used" : "");
}

/* ---- the taskbar icon ---- */

/* While the extra cores run: one column for each core, up to eight, on a 16 by 16
 * square, in the logo's colours but lighter, to be seen on black. Otherwise the
 * logo. */
static COLORREF icon_colour(vc_u32 core)
{
    return core == 0 ? RGB(255, 128, 0) : core % 2 ? RGB(0, 224, 224) : RGB(176, 128, 255);
}

static HICON draw_load(void)
{
    HDC screen = GetDC(NULL);
    HDC dc = CreateCompatibleDC(screen);
    HBITMAP colour = CreateCompatibleBitmap(screen, 16, 16);
    HBITMAP mask = CreateBitmap(16, 16, 1, 1, NULL);
    HGDIOBJ old;
    ICONINFO info;
    RECT r;
    vc_u32 columns = bars > 8 ? 8 : bars;
    vc_u32 each = 14 / (columns ? columns : 1);
    vc_u32 i;
    HICON made;

    old = SelectObject(dc, colour);
    SetRect(&r, 0, 0, 16, 16);
    FillRect(dc, &r, (HBRUSH)GetStockObject(BLACK_BRUSH));
    for (i = 0; i < columns; i++) {
        vc_u32 high = load[i] == NO_LOAD ? 0 : (load[i] * 14 + 50) / 100;

        r.left = 1 + (int)(i * each);
        r.right = r.left + (int)(each > 1 ? each - 1 : 1);
        r.bottom = 15;
        r.top = r.bottom - (int)(high ? high : 1);
        {
            HBRUSH bar = CreateSolidBrush(icon_colour(i));

            FillRect(dc, &r, bar);
            DeleteObject(bar);
        }
    }
    SelectObject(dc, mask);
    PatBlt(dc, 0, 0, 16, 16, BLACKNESS);
    SelectObject(dc, old);
    info.fIcon = TRUE;
    info.xHotspot = info.yHotspot = 0;
    info.hbmMask = mask;
    info.hbmColor = colour;
    made = CreateIconIndirect(&info);
    DeleteObject(mask);
    DeleteObject(colour);
    DeleteDC(dc);
    ReleaseDC(NULL, screen);
    return made;
}

static HICON draw_icon(void)
{
    if (!have_status || !status.running) {
        return (HICON)LoadImage(GetModuleHandle(NULL), MAKEINTRESOURCE(1), IMAGE_ICON, 16, 16, 0);
    }
    return draw_load();
}

static void show_icon(void)
{
    static vc_u32 drawn[MAX_BARS + 1];
    NOTIFYICONDATA data;
    vc_u32 now[MAX_BARS + 1];
    vc_u32 i;
    HICON old = icon;

    memset(&data, 0, sizeof data);
    data.cbSize = sizeof data;
    data.hWnd = window;
    data.uID = 1;
    if (!icon_wanted) {
        if (icon_on) {
            Shell_NotifyIcon(NIM_DELETE, &data);
            icon_on = 0;
        }
        return;
    }
    /* Only what can be seen counts as a change: 14 steps for each core. */
    memset(now, 0, sizeof now);
    now[MAX_BARS] = bars * 8 + (vc_u32)have_status * 4 + status.off * 2 +
                    (status.running != 0);
    for (i = 0; i < bars; i++) {
        now[i] = load[i] == NO_LOAD ? 0 : (load[i] * 14 + 50) / 100;
    }
    if (icon_on && memcmp(now, drawn, sizeof now) == 0) {
        return;
    }
    memcpy(drawn, now, sizeof now);
    icon = draw_icon();
    data.uFlags = NIF_ICON | NIF_TIP | NIF_MESSAGE;
    data.uCallbackMessage = TRAY_MESSAGE;
    data.hIcon = icon;
    if (have_status) {
        sprintf(data.szTip, "VelocityCore: core 0 %lu%%, %lu extra, %s",
                load[0] == NO_LOAD ? 0 : load[0], status.available,
                status.off ? "off" : status.running ? "running" : "asleep");
    } else {
        strcpy(data.szTip, "VelocityCore: no driver");
    }
    if (!Shell_NotifyIcon(icon_on ? NIM_MODIFY : NIM_ADD, &data) && icon_on) {
        Shell_NotifyIcon(NIM_ADD, &data);
    }
    icon_on = 1;
    if (old) {
        DestroyIcon(old);
    }
}

/* ---- the window ---- */

static int lower_part(void)
{
    vc_u32 rows = bars > 1 ? bars : 1;

    return BAR_TOP + (int)rows * BAR_STEP + 10;
}

static void paint_logo(HDC dc)
{
    HDC from = CreateCompatibleDC(dc);
    HGDIOBJ old = SelectObject(from, logo);
    BITMAP size;
    RECT r;

    SetRect(&r, 0, 0, WIDTH, BAND);
    FillRect(dc, &r, (HBRUSH)GetStockObject(WHITE_BRUSH));
    if (logo && GetObject(logo, sizeof size, &size)) {
        BitBlt(dc, (WIDTH - size.bmWidth) / 2, (BAND - size.bmHeight) / 2, size.bmWidth,
               size.bmHeight, from, 0, 0, SRCCOPY);
    }
    SelectObject(from, old);
    DeleteDC(from);
}

/* The logo's colours: Windows' core orange, the others teal and violet. */
static COLORREF core_colour(vc_u32 core)
{
    return core == 0 ? RGB(248, 104, 0) : core % 2 ? RGB(0, 142, 149) : RGB(84, 32, 181);
}

static void paint(HDC dc)
{
    HGDIOBJ old = SelectObject(dc, font);
    RECT r;
    char text[160];
    vc_u32 i;

    SetBkColor(dc, GetSysColor(COLOR_BTNFACE));
    SetTextColor(dc, GetSysColor(COLOR_BTNTEXT));
    for (i = 0; i < 3; i++) {
        SetRect(&r, LEFT, BAND + 10 + (int)i * 18, WIDTH - LEFT, BAND + 28 + (int)i * 18);
        ExtTextOut(dc, r.left, r.top, ETO_OPAQUE | ETO_CLIPPED, &r, head[i],
                   (UINT)strlen(head[i]), NULL);
    }
    for (i = 0; i < bars; i++) {
        int top = BAR_TOP + (int)i * BAR_STEP;
        vc_u32 level = load[i] == NO_LOAD ? 0 : load[i];

        if (i == 0) {
            strcpy(text, "Core 0 (Windows)");
        } else {
            sprintf(text, "Worker %lu, %s", i, kind_text(status.worker[i - 1].kind));
        }
        SetRect(&r, LEFT, top, BAR_LEFT - 4, top + BAR_STEP);
        ExtTextOut(dc, r.left, r.top, ETO_OPAQUE | ETO_CLIPPED, &r, text,
                   (UINT)strlen(text), NULL);
        SetRect(&r, BAR_LEFT, top + 1, BAR_LEFT + BAR_WIDTH, top + 13);
        DrawEdge(dc, &r, BDR_SUNKENOUTER, BF_RECT | BF_ADJUST);
        {
            RECT part = r;

            part.right = r.left + (int)((r.right - r.left) * level / 100);
            {
                HBRUSH full = CreateSolidBrush(core_colour(i));

                FillRect(dc, &part, full);
                DeleteObject(full);
            }
            part.left = part.right;
            part.right = r.right;
            FillRect(dc, &part, (HBRUSH)GetStockObject(WHITE_BRUSH));
        }
        if (load[i] == NO_LOAD) {
            strcpy(text, "?");
        } else if (i && !status.running) {
            strcpy(text, status.off ? "off" : "asleep");
        } else if (i && status.worker[i - 1].state == VELCORE_WORKER_FAULTED) {
            strcpy(text, "FAULT");
        } else {
            sprintf(text, "%lu%%", load[i]);
        }
        SetRect(&r, BAR_LEFT + BAR_WIDTH + 6, top, WIDTH - LEFT, top + BAR_STEP);
        ExtTextOut(dc, r.left, r.top, ETO_OPAQUE | ETO_CLIPPED, &r, text,
                   (UINT)strlen(text), NULL);
    }
    SelectObject(dc, old);
}

static void place_controls(void)
{
    static const struct {
        int id, x, y, w, h;
    } place[] = {
        { ID_USE, 12, 0, 190, 20 }, { ID_TRAY, 12, 24, 190, 20 },
        { 200, 216, 2, 90, 16 }, { ID_WORKERS, 308, 0, 108, 200 },
        { 201, 216, 28, 90, 16 }, { ID_THREADS, 308, 26, 108, 100 },
        { ID_APPLY, 12, 60, 90, 24 }, { ID_TEST, 110, 60, 90, 24 },
        { ID_REPORT, 208, 60, 100, 24 }, { IDCANCEL, 326, 60, 90, 24 },
        { ID_UPDATE, 12, 90, 188, 24 }, { ID_SEND, 208, 90, 100, 24 }
    };
    int top = lower_part();
    RECT r;
    int i;

    for (i = 0; i < (int)(sizeof place / sizeof place[0]); i++) {
        MoveWindow(GetDlgItem(window, place[i].id), place[i].x, top + place[i].y, place[i].w,
                   place[i].h, TRUE);
    }
    SetRect(&r, 0, 0, WIDTH, top + 126);
    AdjustWindowRect(&r, WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX, FALSE);
    SetWindowPos(window, NULL, 0, 0, r.right - r.left, r.bottom - r.top,
                 SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
}

static void refresh(int all)
{
    static vc_u32 placed;

    measure();
    show_icon();
    if (!IsWindowVisible(window) || IsIconic(window)) {
        return;
    }
    if (bars != placed || all) {
        placed = bars;
        place_controls();
        InvalidateRect(window, NULL, TRUE);
    } else if (memcmp(load, shown, sizeof load) || memcmp(head, shown_head, sizeof head)) {
        RECT r;

        SetRect(&r, 0, BAND, WIDTH, lower_part()); /* not the logo, nor the controls */
        InvalidateRect(window, &r, FALSE);
    }
    memcpy(shown, load, sizeof load);
    memcpy(shown_head, head, sizeof head);
}

static HWND add(const char *kind, const char *text, DWORD style, int id)
{
    HWND made = CreateWindow(kind, text, WS_CHILD | WS_VISIBLE | style, 0, 0, 10, 10, window,
                             (HMENU)id, GetModuleHandle(NULL), NULL);

    SendMessage(made, WM_SETFONT, (WPARAM)font, FALSE);
    return made;
}

/* ---- settings ---- */

static vc_u32 setting(const char *name)
{
    HKEY key;
    DWORD value = 0;
    DWORD bytes = sizeof value;

    if (RegOpenKeyEx(HKEY_LOCAL_MACHINE, VC_SETTINGS_KEY, 0, KEY_READ, &key) == 0) {
        if (RegQueryValueEx(key, name, NULL, NULL, (BYTE *)&value, &bytes) != 0) {
            value = 0;
        }
        RegCloseKey(key);
    }
    return value;
}

static int starts_with_windows(void)
{
    HKEY key;
    int there = 0;

    if (RegOpenKeyEx(HKEY_LOCAL_MACHINE, RUN_KEY, 0, KEY_READ, &key) == 0) {
        there = RegQueryValueEx(key, RUN_NAME, NULL, NULL, NULL, NULL) == 0;
        RegCloseKey(key);
    }
    return there;
}

static void show_settings(void)
{
    vc_u32 workers = setting(VC_SETTING_WORKERS);
    vc_u32 threads = setting(VC_SETTING_THREADS);

    CheckDlgButton(window, ID_USE, !setting(VC_SETTING_OFF));
    CheckDlgButton(window, ID_TRAY, starts_with_windows());
    SendDlgItemMessage(window, ID_WORKERS, CB_SETCURSEL, workers > 15 ? 0 : workers, 0);
    SendDlgItemMessage(window, ID_THREADS, CB_SETCURSEL, threads > 2 ? 0 : threads, 0);
}

static void apply(void)
{
    HKEY key;
    DWORD made;
    DWORD off = !IsDlgButtonChecked(window, ID_USE);
    DWORD workers = (DWORD)SendDlgItemMessage(window, ID_WORKERS, CB_GETCURSEL, 0, 0);
    DWORD threads = (DWORD)SendDlgItemMessage(window, ID_THREADS, CB_GETCURSEL, 0, 0);
    DWORD error = 1;
    char command[MAX_PATH + 32];
    int changed = off != (setting(VC_SETTING_OFF) != 0) ||
                  workers != setting(VC_SETTING_WORKERS) ||
                  threads != setting(VC_SETTING_THREADS);

    if (RegCreateKeyEx(HKEY_LOCAL_MACHINE, VC_SETTINGS_KEY, 0, NULL, 0, KEY_ALL_ACCESS, NULL,
                       &key, &made) != 0 ||
        RegSetValueEx(key, VC_SETTING_OFF, 0, REG_DWORD, (BYTE *)&off, 4) != 0 ||
        RegSetValueEx(key, VC_SETTING_WORKERS, 0, REG_DWORD, (BYTE *)&workers, 4) != 0 ||
        RegSetValueEx(key, VC_SETTING_THREADS, 0, REG_DWORD, (BYTE *)&threads, 4) != 0) {
        MessageBox(window, "The settings could not be saved.", TITLE, MB_ICONSTOP);
        return;
    }
    RegCloseKey(key);
    icon_wanted = IsDlgButtonChecked(window, ID_TRAY) != 0;
    if (RegCreateKeyEx(HKEY_LOCAL_MACHINE, RUN_KEY, 0, NULL, 0, KEY_ALL_ACCESS, NULL, &key,
                       &made) == 0) {
        if (icon_wanted) {
            sprintf(command, "\"%s\\VCPANEL.EXE\" /tray", folder);
            RegSetValueEx(key, RUN_NAME, 0, REG_SZ, (BYTE *)command, strlen(command) + 1);
        } else {
            RegDeleteValue(key, RUN_NAME);
        }
        RegCloseKey(key);
    }
    driver = changed ? CreateFile("\\\\.\\VELCORE", 0, 0, NULL, 0, 0, NULL)
                     : INVALID_HANDLE_VALUE;
    if (driver != INVALID_HANDLE_VALUE) {
        error = ask(VC_DIOC_SETTINGS, NULL, 0);
        CloseHandle(driver);
        driver = INVALID_HANDLE_VALUE;
        if (error == ERROR_BUSY) {
            MessageBox(window, "A program is using the cores now. The settings take effect "
                       "when the cores next start, at the latest when Windows restarts.",
                       TITLE, MB_ICONINFORMATION);
        }
    }
    refresh(1);
}

/* ---- test and report ---- */

static HANDLE run(const char *program, const char *arguments, WORD show)
{
    STARTUPINFO startup;
    PROCESS_INFORMATION process;
    char command[MAX_PATH + 80];

    memset(&startup, 0, sizeof startup);
    startup.cb = sizeof startup;
    startup.dwFlags = STARTF_USESHOWWINDOW;
    startup.wShowWindow = show;
    sprintf(command, "\"%s\\%s\" %s", folder, program, arguments);
    if (!CreateProcess(NULL, command, NULL, NULL, FALSE, CREATE_NEW_CONSOLE, NULL, folder,
                       &startup, &process)) {
        return NULL;
    }
    CloseHandle(process.hThread);
    return process.hProcess;
}

static void append(FILE *to, const char *name, const char *title)
{
    FILE *from = fopen(name, "r");
    char line[256];

    if (!from) {
        return;
    }
    fprintf(to, "\n==== %s\n", title);
    while (fgets(line, sizeof line, from)) {
        fputs(line, to);
    }
    fclose(from);
}

/* The graphics cards that are there now: name, and PCI vendor and device. Windows lists
 * the devices it runs under HKEY_DYN_DATA, each with its place under HKLM\Enum. Cards
 * taken out long ago are only in the second. */
static void write_cards(FILE *f)
{
    HKEY list;
    DWORD i;
    char name[64];

    if (RegOpenKeyEx(HKEY_DYN_DATA, "Config Manager\\Enum", 0, KEY_READ, &list) != 0) {
        return;
    }
    for (i = 0; RegEnumKey(list, i, name, sizeof name) == 0; i++) {
        HKEY key;
        char place[MAX_PATH] = "";
        char path[MAX_PATH + 8];
        char kind[32] = "";
        char text[128] = "";
        DWORD bytes = sizeof place - 1;

        if (RegOpenKeyEx(list, name, 0, KEY_READ, &key) != 0) {
            continue;
        }
        RegQueryValueEx(key, "HardWareKey", NULL, NULL, (BYTE *)place, &bytes);
        RegCloseKey(key);
        sprintf(path, "Enum\\%s", place);
        if (!place[0] || RegOpenKeyEx(HKEY_LOCAL_MACHINE, path, 0, KEY_READ, &key) != 0) {
            continue;
        }
        bytes = sizeof kind - 1;
        RegQueryValueEx(key, "Class", NULL, NULL, (BYTE *)kind, &bytes);
        bytes = sizeof text - 1;
        RegQueryValueEx(key, "DeviceDesc", NULL, NULL, (BYTE *)text, &bytes);
        RegCloseKey(key);
        if (stricmp(kind, "Display") != 0) {
            continue;
        }
        fprintf(f, "Display: %s", text[0] ? text : "no name");
        if (strnicmp(place, "PCI\\VEN_", 8) == 0 && strlen(place) >= 21) {
            place[21] = 0; /* PCI\VEN_xxxx&DEV_xxxx, without the slot and the maker's number */
            fprintf(f, ", %s", strupr(place));
        }
        fprintf(f, "\n");
    }
    RegCloseKey(list);
}

static int save_report(void)
{
    static const char *const sources[] = { "none", "ACPI table", "MP table", "trying" };
    FILE *f;
    OSVERSIONINFO windows;
    SYSTEMTIME now;
    MEMORYSTATUS memory;
    HANDLE survey;
    vc_u32 i;

    survey = run("VCSURVEY.EXE", "", SW_HIDE);
    if (survey) {
        WaitForSingleObject(survey, 15000);
        CloseHandle(survey);
    }
    f = fopen("VCREPORT.TXT", "w");
    if (!f) {
        return 0;
    }
    windows.dwOSVersionInfoSize = sizeof windows;
    GetVersionEx(&windows);
    GetLocalTime(&now);
    memory.dwLength = sizeof memory;
    GlobalMemoryStatus(&memory);
    look();
    fprintf(f, "VelocityCore report. It holds no names, files or addresses of yours.\n");
    /* VCSETUP finds the version of this file by these words. */
    fprintf(f, "VelocityCore " VC_VERSION_STRING " panel, build %s, %04u-%02u-%02u %02u:%02u\n",
            VC_BUILD_ID, now.wYear, now.wMonth, now.wDay, now.wHour, now.wMinute);
    fprintf(f, "Windows %lu.%lu.%lu %s, %lu MB of memory\n", windows.dwMajorVersion,
            windows.dwMinorVersion, windows.dwBuildNumber & 0xFFFF, windows.szCSDVersion,
            (DWORD)memory.dwTotalPhys >> 20);
    write_cards(f);
    if (!have_status) {
        fprintf(f, "Driver: none that answers\n");
    } else {
        fprintf(f, "Driver %lu.%lu.%lu: %s\n", status.driver_version >> 16,
                (status.driver_version >> 8) & 255, status.driver_version & 255,
                reason_text(status.reason));
        fprintf(f, "Found by %s, %lu could be workers, %lu hyperthreads left out, %lu running, "
                "%lu clients\n", sources[status.found_by & 3], status.available,
                status.left_out, status.running, status.clients);
        fprintf(f, "%lu cycles in a microsecond, core 0 features %lX, sleep %s\n",
                status.cycles_per_us, status.core0_features,
                status.mwait ? "MWAIT" : "HLT or not started");
        fprintf(f, "Settings: off %lu, most workers %lu, hyperthreads %lu\n", status.off,
                status.max_workers, status.threads);
        fprintf(f, "Times the computer slept since the driver was loaded: %lu\n",
                status.suspends);
        for (i = 0; i < status.available && i < VC_MAX_WORKERS; i++) {
            fprintf(f, "Worker %lu: %s, state %lu, features %lX, %lu jobs, %lu faults\n",
                    i + 1, kind_text(status.worker[i].kind), status.worker[i].state,
                    status.worker[i].features, status.worker[i].jobs,
                    status.worker[i].faults);
        }
    }
    append(f, "VCTEST.TXT", "Last test");
    append(f, "VCSETUP.LOG", "Last setup");
    append(f, "VCUPDATE.LOG", "Last update check or report sent");
    append(f, "VCSURVEY.TXT", "Processor survey");
    fclose(f);
    return 1;
}

static void end_test(void)
{
    DWORD code = 1;

    GetExitCodeProcess(test, &code);
    CloseHandle(test);
    test = NULL;
    EnableWindow(GetDlgItem(window, ID_TEST), TRUE);
    SetDlgItemText(window, ID_TEST, "&Test");
    MessageBox(window,
               code == 0 ? "The test passed on the extra cores."
               : code == 2 ? "The test passed, but only on the normal processor, because no "
                             "extra core is in use."
                           : "The test FAILED. Please save a report and send it.",
               TITLE, code == 1 ? MB_ICONSTOP : MB_ICONINFORMATION);
}

/* ---- messages ---- */

static void open_window(void)
{
    /* Twice: the first call in a program does what its starter asked for. */
    ShowWindow(window, SW_SHOWNORMAL);
    ShowWindow(window, SW_SHOWNORMAL);
    SetForegroundWindow(window);
    show_settings();
    refresh(1);
}

static void menu(void)
{
    HMENU m = CreatePopupMenu();
    POINT at;

    AppendMenu(m, MF_STRING, ID_OPEN, "&Open VelocityCore");
    AppendMenu(m, MF_SEPARATOR, 0, NULL);
    AppendMenu(m, MF_STRING, ID_EXIT, "E&xit");
    SetMenuDefaultItem(m, ID_OPEN, FALSE);
    GetCursorPos(&at);
    SetForegroundWindow(window); /* so that a click elsewhere closes the menu */
    TrackPopupMenu(m, TPM_RIGHTBUTTON, at.x, at.y, 0, window, NULL);
    PostMessage(window, WM_NULL, 0, 0);
    DestroyMenu(m);
}

static void close_window(void)
{
    if (icon_wanted) {
        ShowWindow(window, SW_HIDE);
    } else {
        DestroyWindow(window);
    }
}

static void command(int id)
{
    switch (id) {
    case ID_APPLY:
        apply();
        break;
    case ID_TEST:
        test = run("VCTEST.EXE", "/quick /log VCTEST.TXT", SW_HIDE);
        if (test) {
            EnableWindow(GetDlgItem(window, ID_TEST), FALSE);
            SetDlgItemText(window, ID_TEST, "Testing...");
        } else {
            MessageBox(window, "VCTEST.EXE is not here.", TITLE, MB_ICONSTOP);
        }
        break;
    case ID_REPORT: {
        char text[MAX_PATH + 80];
        HCURSOR old = SetCursor(LoadCursor(NULL, IDC_WAIT));
        int saved = save_report();

        SetCursor(old);
        sprintf(text, saved ? "Saved as %s\\VCREPORT.TXT" : "The report could not be written "
                "in %s", folder);
        MessageBox(window, text, TITLE, saved ? MB_ICONINFORMATION : MB_ICONSTOP);
        break;
    }
    case ID_UPDATE: /* another program, so that this one never uses the network */
    case ID_SEND: { /* it shows the report and asks before it sends anything */
        HANDLE update;

        if (id == ID_SEND) {
            HCURSOR old = SetCursor(LoadCursor(NULL, IDC_WAIT));
            int saved = save_report();

            SetCursor(old);
            if (!saved) {
                MessageBox(window, "The report could not be written.", TITLE, MB_ICONSTOP);
                break;
            }
        }
        update = run("VCUPDATE.EXE", id == ID_SEND ? "/report" : "", SW_SHOWNORMAL);
        if (update) {
            CloseHandle(update);
        } else {
            MessageBox(window, "VCUPDATE.EXE is not here.", TITLE, MB_ICONSTOP);
        }
        break;
    }
    case ID_OPEN:
        open_window();
        break;
    case IDCANCEL:
        close_window();
        break;
    case ID_EXIT:
        DestroyWindow(window);
        break;
    }
}

static LRESULT CALLBACK procedure(HWND handle, UINT message, WPARAM w, LPARAM l)
{
    if (message == taskbar_made && taskbar_made) { /* Explorer was restarted */
        icon_on = 0;
        show_icon();
        return 0;
    }
    switch (message) {
    case WM_TIMER:
        if (test && WaitForSingleObject(test, 0) == WAIT_OBJECT_0) {
            end_test();
        }
        refresh(0);
        return 0;
    case WM_PAINT: {
        PAINTSTRUCT p;

        BeginPaint(handle, &p);
        if (p.rcPaint.top < BAND) {
            paint_logo(p.hdc);
        }
        paint(p.hdc);
        EndPaint(handle, &p);
        return 0;
    }
    case WM_COMMAND:
        if (HIWORD(w) == BN_CLICKED) {
            command(LOWORD(w));
        }
        return 0;
    case TRAY_MESSAGE:
        if (l == WM_LBUTTONDBLCLK) {
            open_window();
        } else if (l == WM_RBUTTONUP) {
            menu();
        }
        return 0;
    case WM_SETFOCUS: /* the keyboard works only from one of the controls */
        SetFocus(GetDlgItem(handle, ID_USE));
        return 0;
    case WM_CLOSE:
        close_window();
        return 0;
    case WM_DESTROY:
        KillTimer(handle, TIMER);
        icon_wanted = 0;
        show_icon();
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProc(handle, message, w, l);
}

int PASCAL WinMain(HINSTANCE instance, HINSTANCE before, LPSTR line, int show)
{
    static const char *const threads[] = { "Automatic", "Never", "Use all" };
    WNDCLASS c;
    MSG m;
    HWND other;
    char *name;
    char text[16];
    int tray = strstr(strlwr(line), "/tray") != NULL;
    int i;

    before = before;
    GetModuleFileName(NULL, folder, sizeof folder);
    name = strrchr(folder, '\\');
    if (name) {
        *name = 0;
    }
    SetCurrentDirectory(folder);
    if (strstr(line, "/report")) {
        return !save_report();
    }
    other = FindWindow(WINDOW_CLASS, NULL);
    if (other) {
        if (!tray) {
            PostMessage(other, WM_COMMAND, ID_OPEN, 0);
        }
        return 0;
    }
    memset(&c, 0, sizeof c);
    c.lpfnWndProc = procedure;
    c.hInstance = instance;
    c.hIcon = LoadIcon(instance, MAKEINTRESOURCE(1));
    c.hCursor = LoadCursor(NULL, IDC_ARROW);
    c.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
    c.lpszClassName = WINDOW_CLASS;
    if (!RegisterClass(&c)) {
        return 1;
    }
    taskbar_made = RegisterWindowMessage("TaskbarCreated");
    font = (HFONT)GetStockObject(DEFAULT_GUI_FONT);
    logo = LoadBitmap(instance, MAKEINTRESOURCE(2));
    window = CreateWindow(WINDOW_CLASS, TITLE,
                          WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX,
                          CW_USEDEFAULT, CW_USEDEFAULT, WIDTH, 300, NULL, NULL, instance, NULL);
    if (!window) {
        return 1;
    }
    add("BUTTON", "&Use the extra cores", WS_TABSTOP | BS_AUTOCHECKBOX, ID_USE);
    add("BUTTON", "Show the &load in the taskbar", WS_TABSTOP | BS_AUTOCHECKBOX, ID_TRAY);
    add("STATIC", "&Most workers:", 0, 200);
    add("COMBOBOX", "", WS_TABSTOP | WS_VSCROLL | CBS_DROPDOWNLIST, ID_WORKERS);
    add("STATIC", "&Hyperthreads:", 0, 201);
    add("COMBOBOX", "", WS_TABSTOP | CBS_DROPDOWNLIST, ID_THREADS);
    add("BUTTON", "&Apply", WS_TABSTOP | BS_PUSHBUTTON, ID_APPLY);
    add("BUTTON", "&Test", WS_TABSTOP | BS_PUSHBUTTON, ID_TEST);
    add("BUTTON", "Save &report", WS_TABSTOP | BS_PUSHBUTTON, ID_REPORT);
    add("BUTTON", "Close", WS_TABSTOP | BS_PUSHBUTTON, IDCANCEL);
    add("BUTTON", "&Check for updates...", WS_TABSTOP | BS_PUSHBUTTON, ID_UPDATE);
    add("BUTTON", "&Send report...", WS_TABSTOP | BS_PUSHBUTTON, ID_SEND);
    SendDlgItemMessage(window, ID_WORKERS, CB_ADDSTRING, 0, (LPARAM) "All");
    for (i = 1; i < 16; i++) {
        sprintf(text, "%d", i);
        SendDlgItemMessage(window, ID_WORKERS, CB_ADDSTRING, 0, (LPARAM)text);
    }
    for (i = 0; i < 3; i++) {
        SendDlgItemMessage(window, ID_THREADS, CB_ADDSTRING, 0, (LPARAM)threads[i]);
    }
    icon_wanted = tray || starts_with_windows();
    start_windows_counter();
    last_tick = GetTickCount();
    measure();
    show_settings();
    if (!tray) {
        ShowWindow(window, show);
    }
    refresh(1);
    SetTimer(window, TIMER, 1000, NULL);
    while (GetMessage(&m, NULL, 0, 0) > 0) {
        if (!IsDialogMessage(window, &m)) {
            TranslateMessage(&m);
            DispatchMessage(&m);
        }
    }
    stop_windows_counter();
    return 0;
}
