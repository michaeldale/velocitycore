/*
 * VCUPDATE.EXE: looks for a newer VelocityCore and installs it. The panel's "Check for
 * updates" button starts it. With /report it sends a report instead (vcreport.c). It is the only VelocityCore program that uses the network,
 * and it does so only after its own button is pressed too.
 *
 * For updates it sends the installed version and nothing else, to one server. The connection is plain
 * HTTP, which anybody on the way can change, so nothing the server says counts until the
 * release file's Ed25519 signature is right for the key in release_key.h. The size and
 * SHA-256 of the package come from that signed file. The package's own VCSETUP then does
 * the update, and does not replace a newer version.
 *
 * VCUPDATE.LOG beside the program says how the last check, or report, went.
 *
 * A build for tests (build.ps1 -TestUpdates) trusts the public test key instead, and has:
 *   /server=<host>:<port>   another server
 *   /winsock                without WinInet
 *   /quiet                  no window and no question. Exit code: 0 no newer version,
 *                           1 failed, 2 setup was started. With /report: 0 sent, 1 not
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <process.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "velocitycore/build.h"
#include "velocitycore/panel.h"
#include "velocitycore/release.h"
#include "velocitycore/release_key.h"
#include "velocitycore/sha256.h"
#include "velocitycore/update.h"
#include "velocitycore/zipread.h"
#include "vcnet.h"
#include "vcupdate.h"

#define TITLE "VelocityCore update"
#define RELEASES "https://github.com/michaeldale/velocitycore/releases"
#define FINISHED (WM_USER + 1)
#define PACKAGE_MAX 0x1000000ul
#define NOTES_MAX 16000

/* Releases before 1.0 are pre-releases, which the server lists as beta. That list also
 * has the others. */
#if VC_VERSION_MAJOR == 0
#define CHANNEL "beta"
#else
#define CHANNEL "stable"
#endif

#define ID_TEXT 100
#define ID_NOTES 101
#define WIDTH 400

enum { ASK, CHECKING, OFFER, LOADING, READY, ENDED }; /* what the window shows */

static HWND window;
static HFONT font;
static int stage = ASK;
char vcu_server[VC_UPDATE_HOST_MAX] = VC_UPDATE_HOST;
WORD vcu_port = VC_UPDATE_PORT;
char vcu_folder[MAX_PATH];
static char unpacked[MAX_PATH + 16];
static char problem[320];  /* empty: it worked */
static int newer;          /* the check found a newer version */
static struct vc_release_info release;
static char package_path[VC_UPDATE_PATH_MAX];
static char notes[NOTES_MAX + 1];
static volatile DWORD loaded;

/* ---- fetching ---- */

struct memory {
    BYTE *bytes;
    DWORD room;
    DWORD used;
    int may_cut; /* the rest is thrown away, not refused */
};

static BOOL keep(void *context, const BYTE *data, DWORD length)
{
    struct memory *m = (struct memory *)context;

    if (length > m->room - m->used) {
        if (!m->may_cut) {
            return FALSE;
        }
        length = m->room - m->used;
    }
    memcpy(m->bytes + m->used, data, length);
    m->used += length;
    loaded = m->used;
    return TRUE;
}

static int fetch(const char *path, void *to, DWORD room, int may_cut, DWORD *used)
{
    struct memory m;
    DWORD status;
    int result;

    m.bytes = (BYTE *)to;
    m.room = room;
    m.used = 0;
    m.may_cut = may_cut;
    result = vc_net_get(vcu_server, vcu_port, path, keep, &m, &status);
    *used = m.used;
    return result == VC_NET_OK && status != 200 ? VC_NET_FAILED : result;
}

/* The path of an address in a reply. The host in it is not used: this program talks to
 * one server only. */
static int reply_path(const char *reply, DWORD length, const char *section, const char *key,
                      char *path)
{
    char url[VC_UPDATE_HOST_MAX + VC_UPDATE_PATH_MAX + 16];
    struct vc_update_url parts;

    path[0] = 0;
    if (!vc_update_ini_value(reply, length, section, key, url, sizeof url) ||
        !vc_update_url_split(url, &parts)) {
        return 0;
    }
    strcpy(path, parts.path);
    return 1;
}

/* ---- the check ---- */

static void check(void)
{
    char reply[4096];
    char signed_text[4096];
    char path[VC_UPDATE_PATH_MAX];
    char value[64];
    vc_u8 key[32];
    vc_u32 covered;
    DWORD length;
    DWORD signed_length;
    DWORD notes_length;
    int result;

    newer = 0;
    problem[0] = 0;
    notes[0] = 0;
    if (!vc_release_hex_digest(VC_RELEASE_PUBLIC_KEY_HEX, key)) {
        strcpy(problem, "This build has no key to check updates with, so it cannot update. "
               "New versions are at " RELEASES);
        return;
    }
    result = fetch(VC_UPDATE_CHECK_PATH "?app=" VC_UPDATE_APP "&version=" VC_VERSION_STRING
                   "&family=" VC_UPDATE_FAMILY "&channel=" CHANNEL, reply, sizeof reply, 0, &length);
    if (result != VC_NET_OK) {
        sprintf(problem, result == VC_NET_NO_NETWORK
                ? "%s could not be reached. Is this computer connected to the Internet?"
                : "The answer from %s could not be read.", vcu_server);
        return;
    }
    if (!vc_update_ini_value(reply, length, "update", "status", value, sizeof value)) {
        sprintf(problem, "The answer from %s could not be read.", vcu_server);
        return;
    }
    if (strcmp(value, "current") == 0) {
        return;
    }
    if (strcmp(value, "update") != 0) {
        sprintf(problem, "The server has no VelocityCore to offer (%s).", value);
        return;
    }
    if (!reply_path(reply, length, "update", "signed", path) ||
        !reply_path(reply, length, "package", "url", package_path)) {
        strcpy(problem, "There is a newer version, but it is not signed, so it cannot be "
               "installed from here. It is at " RELEASES);
        return;
    }
    if (fetch(path, signed_text, sizeof signed_text, 0, &signed_length) != VC_NET_OK) {
        strcpy(problem, "The release file could not be downloaded.");
        return;
    }
    if (!vc_release_verify(signed_text, signed_length, key, &covered)) {
        strcpy(problem, "The signature of the new version is wrong. It may have been changed on "
               "the way. Nothing was installed.");
        return;
    }
    if (!vc_release_read(signed_text, covered, VC_UPDATE_APP, VC_UPDATE_FAMILY, &release)) {
        strcpy(problem, "The release file is not one for this program. Nothing was installed.");
        return;
    }
    /* A genuine file of an older version is signed too. */
    if (vc_update_version_compare(release.version, VC_VERSION_STRING) != 1) {
        sprintf(problem, "The server offered version %s, which is not newer. Nothing was "
                "installed.", release.version);
        return;
    }
    newer = 1;
    /* The notes are not signed. They are shown as text and nothing else. */
    if (reply_path(reply, length, "update", "notes", path) &&
        fetch(path, notes, NOTES_MAX, 1, &notes_length) == VC_NET_OK) {
        notes[notes_length] = 0;
    } else {
        notes[0] = 0;
    }
}

/* ---- the download ---- */

/* An empty folder of our own in the temporary folder. */
static int clear_folder(void)
{
    WIN32_FIND_DATA found;
    HANDLE search;
    char name[MAX_PATH * 2 + 20];

    if (!GetTempPath(MAX_PATH, unpacked)) {
        return 0;
    }
    strcat(unpacked, "VCUPDATE");
    CreateDirectory(unpacked, NULL);
    sprintf(name, "%s\\*.*", unpacked);
    search = FindFirstFile(name, &found);
    if (search == INVALID_HANDLE_VALUE) {
        return 0;
    }
    do {
        if (!(found.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) {
            sprintf(name, "%s\\%s", unpacked, found.cFileName);
            SetFileAttributes(name, FILE_ATTRIBUTE_NORMAL);
            DeleteFile(name);
        }
    } while (FindNextFile(search, &found));
    FindClose(search);
    return 1;
}

static int write_file(const char *name, const BYTE *bytes, DWORD length)
{
    char path[MAX_PATH + 40];
    HANDLE file;
    DWORD written = 0;
    int worked;

    sprintf(path, "%s\\%s", unpacked, name);
    /* CREATE_NEW: a file that could not be deleted is not mistaken for ours. */
    file = CreateFile(path, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
    if (file == INVALID_HANDLE_VALUE) {
        return 0;
    }
    worked = WriteFile(file, bytes, length, &written, NULL) && written == length;
    return CloseHandle(file) && worked;
}

static void unpack(const BYTE *zip_bytes)
{
    static const char *const needed[] = { "VCSETUP.EXE", "VELCORE.VXD", "VCPANEL.EXE",
                                          "VCUPDATE.EXE" };
    struct vc_zip zip;
    struct vc_zip_entry entry;
    struct vc_inflate_state *state = NULL;
    char name[13];
    BYTE *bytes;
    vc_u32 length;
    unsigned have = 0;
    vc_u16 i;
    int n;
    int worked;

    if (vc_zip_open(&zip, zip_bytes, release.size) != VC_ZIP_OK) {
        strcpy(problem, "The package is not a zip file this program can read.");
        return;
    }
    if (!clear_folder()) {
        strcpy(problem, "There is no temporary folder to unpack to.");
        return;
    }
    state = (struct vc_inflate_state *)malloc(sizeof *state);
    for (i = 0; state && i < zip.entry_count; i++) {
        if (vc_zip_entry_at(&zip, i, &entry) != VC_ZIP_OK ||
            !vc_zip_package_name(&entry, name) || entry.uncompressed_size > PACKAGE_MAX) {
            strcpy(problem, "The package has a file in it that does not belong there.");
            break;
        }
        bytes = (BYTE *)malloc(entry.uncompressed_size + 1);
        if (!bytes) {
            strcpy(problem, "There is not enough memory to unpack the package.");
            break;
        }
        worked = vc_zip_extract(&zip, i, state, bytes, entry.uncompressed_size, &length) ==
                     VC_ZIP_OK && write_file(name, bytes, length);
        free(bytes);
        if (!worked) {
            sprintf(problem, "%s could not be unpacked to %s. Is the disk full, or is a setup "
                    "still open?", name, unpacked);
            break;
        }
        for (n = 0; n < 4; n++) {
            if (stricmp(name, needed[n]) == 0) {
                have |= 1u << n;
            }
        }
    }
    if (!state) {
        strcpy(problem, "There is not enough memory to unpack the package.");
    }
    free(state);
    if (!problem[0] && have != 15) {
        strcpy(problem, "The package is not complete.");
    }
}

static void download(void)
{
    struct vc_sha256 hash;
    vc_u8 digest[32];
    BYTE *zip;
    DWORD used;
    int result;

    problem[0] = 0;
    loaded = 0;
    zip = release.size <= PACKAGE_MAX ? (BYTE *)malloc(release.size) : NULL;
    if (!zip) {
        strcpy(problem, "There is not enough memory to download the package.");
        return;
    }
    result = fetch(package_path, zip, release.size, 0, &used);
    if (result == VC_NET_OK || result == VC_NET_REFUSED) {
        vc_sha256_init(&hash);
        vc_sha256_update(&hash, zip, used);
        vc_sha256_final(&hash, digest);
        if (result == VC_NET_REFUSED || used != release.size ||
            memcmp(digest, release.sha256, sizeof digest) != 0) {
            strcpy(problem, "The package is not the one that was signed. Nothing was installed.");
        }
    } else {
        strcpy(problem, "The download did not finish. Nothing was installed.");
    }
    if (!problem[0]) {
        unpack(zip);
    }
    free(zip);
}

/* ---- the end ---- */

void vcu_log(const char *what)
{
    char path[MAX_PATH + 16];
    SYSTEMTIME now;
    FILE *f;

    sprintf(path, "%s\\VCUPDATE.LOG", vcu_folder);
    f = fopen(path, "w");
    if (!f) {
        return;
    }
    GetLocalTime(&now);
    fprintf(f, "%04u-%02u-%02u %02u:%02u, version " VC_VERSION_STRING ", build %s\n%s\n", now.wYear,
            now.wMonth, now.wDay, now.wHour, now.wMinute, VC_BUILD_ID, what);
    fclose(f);
}

static HANDLE start_setup(const char *option)
{
    STARTUPINFO startup;
    PROCESS_INFORMATION process;
    char command[MAX_PATH + 60];

    memset(&startup, 0, sizeof startup);
    startup.cb = sizeof startup;
    sprintf(command, "\"%s\\VCSETUP.EXE\" %s", unpacked, option);
    if (!CreateProcess(NULL, command, NULL, NULL, FALSE, 0, NULL, unpacked, &startup, &process)) {
        strcpy(problem, "The new version's setup program could not be started.");
        return NULL;
    }
    CloseHandle(process.hThread);
    return process.hProcess;
}

/* ---- the window ---- */

static unsigned __stdcall work(void *what)
{
    if (what) {
        download();
    } else {
        check();
    }
    PostMessage(window, FINISHED, 0, 0);
    return 0;
}

static void show(const char *text, const char *action, int with_notes)
{
    RECT r;
    int top = with_notes ? 226 : 72;

    SetDlgItemText(window, ID_TEXT, text);
    ShowWindow(GetDlgItem(window, ID_NOTES), with_notes ? SW_SHOW : SW_HIDE);
    MoveWindow(GetDlgItem(window, IDOK), 12, top, 150, 24, TRUE);
    MoveWindow(GetDlgItem(window, IDCANCEL), WIDTH - 102, top, 90, 24, TRUE);
    ShowWindow(GetDlgItem(window, IDOK), action ? SW_SHOW : SW_HIDE);
    if (action) {
        SetDlgItemText(window, IDOK, action);
    }
    SetFocus(GetDlgItem(window, action ? IDOK : IDCANCEL));
    SetRect(&r, 0, 0, WIDTH, top + 36);
    AdjustWindowRect(&r, WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU, FALSE);
    SetWindowPos(window, NULL, 0, 0, r.right - r.left, r.bottom - r.top,
                 SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
}

static void begin(int next)
{
    unsigned id;
    HANDLE thread;

    stage = next;
    show(next == CHECKING ? "Looking for a newer version..." : "Downloading...", NULL, 0);
    thread = (HANDLE)_beginthreadex(NULL, 0x10000, work, next == LOADING ? (void *)1 : NULL, 0,
                                    &id);
    if (!thread) {
        stage = ENDED;
        show("There is not enough memory.", NULL, 0);
        return;
    }
    CloseHandle(thread);
}

static void fail(void)
{
    vcu_log(problem);
    stage = ASK;
    show(problem, "&Try again", 0);
}

static void finished(void)
{
    char text[200];

    if (problem[0]) {
        fail();
    } else if (stage == LOADING) {
        HANDLE setup;

        sprintf(text, "Downloaded and checked version %s, build %s. Its setup was started",
                release.version, release.build);
        setup = start_setup("/update");
        if (!setup) {
            fail();
            return;
        }
        vcu_log(text);
        CloseHandle(setup);
        DestroyWindow(window); /* setup replaces this program too */
    } else if (newer) {
        sprintf(text, "Version %s is available, %lu KB. This computer has " VC_VERSION_STRING
                ".\n\nIts setup closes the panel, and may ask for a restart.", release.version,
                (release.size + 1023) / 1024);
        SetDlgItemText(window, ID_NOTES, notes[0] ? notes : "The release notes could not be read.");
        vcu_log(text);
        stage = OFFER;
        show(text, "&Download and install", 1);
    } else {
        vcu_log("This is the newest version");
        stage = ENDED;
        show("VelocityCore " VC_VERSION_STRING " is the newest version.", NULL, 0);
    }
}

static LRESULT CALLBACK procedure(HWND handle, UINT message, WPARAM w, LPARAM l)
{
    switch (message) {
    case WM_COMMAND:
        if (LOWORD(w) == IDCANCEL) {
            DestroyWindow(handle);
        } else if (LOWORD(w) == IDOK && (stage == ASK || stage == OFFER)) {
            begin(stage == ASK ? CHECKING : LOADING);
        }
        return 0;
    case WM_TIMER:
        if (stage == LOADING && !problem[0]) {
            char text[80];

            sprintf(text, "Downloading: %lu of %lu KB", loaded / 1024,
                    (release.size + 1023) / 1024);
            SetDlgItemText(handle, ID_TEXT, text);
        }
        return 0;
    case FINISHED:
        finished();
        return 0;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProc(handle, message, w, l);
}

static HWND add(const char *kind, DWORD more, DWORD style, int id, int y, int height)
{
    HWND made = CreateWindowEx(more, kind, "", WS_CHILD | style, 12, y, WIDTH - 24, height, window,
                               (HMENU)id, GetModuleHandle(NULL), NULL);

    SendMessage(made, WM_SETFONT, (WPARAM)font, FALSE);
    return made;
}

static int with_window(HINSTANCE instance)
{
    WNDCLASS c;
    MSG m;
    char text[240];

    memset(&c, 0, sizeof c);
    c.lpfnWndProc = procedure;
    c.hInstance = instance;
    c.hIcon = LoadIcon(instance, MAKEINTRESOURCE(1));
    c.hCursor = LoadCursor(NULL, IDC_ARROW);
    c.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
    c.lpszClassName = "VelocityCoreUpdate";
    if (!RegisterClass(&c)) {
        return 1;
    }
    font = (HFONT)GetStockObject(DEFAULT_GUI_FONT);
    window = CreateWindow(c.lpszClassName, TITLE, WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU,
                          CW_USEDEFAULT, CW_USEDEFAULT, WIDTH, 140, NULL, NULL, instance, NULL);
    if (!window) {
        return 1;
    }
    ShowWindow(add("STATIC", 0, 0, ID_TEXT, 12, 54), SW_SHOW);
    add("EDIT", WS_EX_CLIENTEDGE, WS_VSCROLL | WS_TABSTOP | ES_MULTILINE | ES_READONLY, ID_NOTES,
        70, 146);
    add("BUTTON", 0, WS_TABSTOP | BS_DEFPUSHBUTTON, IDOK, 0, 24);
    SetWindowText(add("BUTTON", 0, WS_TABSTOP | WS_VISIBLE | BS_PUSHBUTTON, IDCANCEL, 0, 24),
                  "Close");
    sprintf(text, "This asks %s whether there is a newer version. It sends the version you have, "
            VC_VERSION_STRING ", and nothing else about you or this computer.", vcu_server);
    show(text, "&Check now", 0);
    /* Twice: the first call in a program does what its starter asked for. */
    ShowWindow(window, SW_SHOWNORMAL);
    ShowWindow(window, SW_SHOWNORMAL);
    SetForegroundWindow(window);
    SetFocus(GetDlgItem(window, IDOK));
    SetTimer(window, 1, 500, NULL);
    while (GetMessage(&m, NULL, 0, 0) > 0) {
        if (!IsDialogMessage(window, &m)) {
            TranslateMessage(&m);
            DispatchMessage(&m);
        }
    }
    return 0;
}

#ifdef VC_TEST_UPDATES
/* Setup has to wait for the end of this program, so the script reads its result from
 * VCSETUP.LOG in the temporary folder. */
static int quiet(void)
{
    HANDLE setup;

    check();
    if (!problem[0] && newer) {
        download();
    }
    if (problem[0]) {
        vcu_log(problem);
        return 1;
    }
    if (!newer) {
        vcu_log("This is the newest version");
        return 0;
    }
    setup = start_setup("/install");
    if (!setup) {
        vcu_log(problem);
        return 1;
    }
    CloseHandle(setup);
    vcu_log("Setup was started");
    return 2;
}
#endif

int PASCAL WinMain(HINSTANCE instance, HINSTANCE before, LPSTR line, int show_as)
{
    HANDLE only;
    HWND other;
    char *name;

    before = before;
    show_as = show_as;
    /* VCSETUP waits until this is gone, because it cannot replace a running program. */
    only = CreateMutex(NULL, FALSE, VC_UPDATE_MUTEX);
    if (only && GetLastError() == ERROR_ALREADY_EXISTS) {
        other = FindWindow("VelocityCoreUpdate", NULL);
        if (!other) {
            other = FindWindow("VelocityCoreReport", NULL);
        }
        if (other) {
            SetForegroundWindow(other);
        }
        return 1;
    }
    GetModuleFileName(NULL, vcu_folder, sizeof vcu_folder);
    name = strrchr(vcu_folder, '\\');
    if (name) {
        *name = 0;
    }
#ifdef VC_TEST_UPDATES
    {
        char *at = strstr(line, "/server=");
        unsigned port;

        if (at && sscanf(at + 8, "%63[^: ]:%u", vcu_server, &port) == 2) {
            vcu_port = (WORD)port;
        }
        vc_net_winsock_only = strstr(line, "/winsock") != NULL;
        if (strstr(line, "/quiet")) {
            return strstr(line, "/report") ? vcu_report_quiet() : quiet();
        }
    }
#endif
    return strstr(line, "/report") ? vcu_report_window(instance) : with_window(instance);
}
