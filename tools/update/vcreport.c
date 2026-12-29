/*
 * VCUPDATE.EXE /report: shows VCREPORT.TXT, which the panel has just written, and sends it
 * when "Send report" is pressed. What is shown is all that is sent, with what the person
 * writes in front of it. That goes in the body and not in the address, because addresses
 * end up in the logs of servers and proxies.
 *
 * The server answers with a code to quote, such as V9X-4F7K2Q. It is kept in VCUPDATE.LOG.
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <process.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "velocitycore/update.h"
#include "vcnet.h"
#include "vcupdate.h"

#define TITLE "VelocityCore report"
#define ISSUES "github.com/michaeldale/velocitycore/issues"
#define FINISHED (WM_USER + 1)
#define REPORT_MOST 60000ul /* an edit box of Windows 98 holds 64 KB. The server takes 512 */
#define WORDS_MOST 2000

#define ID_TEXT 100
#define ID_REPORT 101
#define ID_ASK 102
#define ID_WORDS 103
#define WIDTH 460

enum { ASK, SENDING, SENT };

static HWND window;
static HFONT font;
static int stage = ASK;
static char report[REPORT_MOST + 1];
static char words[WORDS_MOST + 1];
static char code[16];
static char problem[400]; /* empty: it was sent */

/* ---- the report ---- */

static int read_report(void)
{
    char path[MAX_PATH + 16];
    FILE *f;
    size_t length;
    size_t i;

    sprintf(path, "%s\\VCREPORT.TXT", vcu_folder);
    f = fopen(path, "rb");
    if (!f) {
        return 0;
    }
    length = fread(report, 1, REPORT_MOST, f);
    fclose(f);
    for (i = 0; i < length; i++) { /* the server refuses a file with a zero in it */
        if (!report[i]) {
            report[i] = '?';
        }
    }
    report[length] = 0;
    return length != 0;
}

struct answer {
    char text[2048];
    DWORD used;
};

static BOOL keep(void *context, const BYTE *data, DWORD length)
{
    struct answer *a = (struct answer *)context;

    if (length > sizeof a->text - a->used) {
        return FALSE;
    }
    memcpy(a->text + a->used, data, length);
    a->used += length;
    return TRUE;
}

static void send_report(void)
{
    static const char before[] = "What happened, in the sender's words:\r\n";
    static const char between[] = "\r\n\r\n";
    struct answer answer;
    struct vc_net_body body;
    char *whole;
    char value[16];
    char message[200];
    DWORD status;
    int result;

    problem[0] = 0;
    code[0] = 0;
    answer.used = 0;
    whole = (char *)malloc(sizeof before + sizeof words + sizeof between + sizeof report);
    if (!whole) {
        strcpy(problem, "There is not enough memory to send the report.");
        return;
    }
    whole[0] = 0;
    if (words[0]) {
        sprintf(whole, "%s%s%s", before, words, between);
    }
    strcat(whole, report);
    body.bytes = (const BYTE *)whole;
    body.length = strlen(whole);
    result = vc_net_post(vcu_server, vcu_port, VC_UPDATE_REPORT_PATH "?app=" VC_UPDATE_APP
                         "&file=VCREPORT.TXT", &body, keep, &answer, &status);
    free(whole);
    if (result == VC_NET_NO_NETWORK) {
        sprintf(problem, "%s could not be reached, so nothing was sent. Is this computer connected "
                "to the Internet?", vcu_server);
        return;
    }
    if (result != VC_NET_OK ||
        !vc_update_ini_value(answer.text, answer.used, "report", "status", value, sizeof value)) {
        strcpy(problem, "The server did not confirm the report. It may have arrived. To be sure, open "
               "an issue at " ISSUES " with VCREPORT.TXT.");
        return;
    }
    if (strcmp(value, "ok") != 0) {
        if (!vc_update_ini_value(answer.text, answer.used, "report", "message", message,
                                 sizeof message)) {
            strcpy(message, "It gave no reason.");
        }
        sprintf(problem, "The server did not take the report. %s", message);
        return;
    }
    if (!vc_update_ini_value(answer.text, answer.used, "report", "report", code, sizeof code) ||
        !vc_update_report_code_valid(code)) {
        code[0] = 0;
        strcpy(problem, "The report was sent, but the server gave no code for it.");
    }
}

static void log_result(void)
{
    char text[80];

    sprintf(text, "Report sent, code %s", code);
    vcu_log(problem[0] ? problem : text);
}

/* ---- the window ---- */

static unsigned __stdcall work(void *unused)
{
    unused = unused;
    send_report();
    PostMessage(window, FINISHED, 0, 0);
    return 0;
}

static void copy_code(void)
{
    HGLOBAL memory = GlobalAlloc(GMEM_MOVEABLE | GMEM_DDESHARE, sizeof code);

    if (memory && OpenClipboard(window)) {
        strcpy((char *)GlobalLock(memory), code);
        GlobalUnlock(memory);
        EmptyClipboard();
        SetClipboardData(CF_TEXT, memory); /* it is Windows' now */
        CloseClipboard();
    } else if (memory) {
        GlobalFree(memory);
    }
}

static void press(void)
{
    unsigned id;
    HANDLE thread;

    if (stage == SENT) {
        copy_code();
        return;
    }
    if (stage != ASK) {
        return;
    }
    GetDlgItemText(window, ID_WORDS, words, sizeof words);
    stage = SENDING;
    EnableWindow(GetDlgItem(window, IDOK), FALSE);
    EnableWindow(GetDlgItem(window, ID_WORDS), FALSE);
    SetDlgItemText(window, ID_TEXT, "Sending...");
    thread = (HANDLE)_beginthreadex(NULL, 0x10000, work, NULL, 0, &id);
    if (thread) {
        CloseHandle(thread);
    } else {
        strcpy(problem, "There is not enough memory to send the report.");
        PostMessage(window, FINISHED, 0, 0);
    }
}

static void finished(void)
{
    char text[300];

    log_result();
    EnableWindow(GetDlgItem(window, IDOK), TRUE);
    if (problem[0]) {
        stage = ASK;
        EnableWindow(GetDlgItem(window, ID_WORDS), TRUE);
        SetDlgItemText(window, ID_TEXT, problem);
        SetDlgItemText(window, IDOK, "&Try again");
    } else {
        stage = SENT;
        sprintf(text, "Thank you. The report's code is %s.\n\nIf you open an issue at " ISSUES
                ", quote that code. Nobody but the developers can read the report.", code);
        SetDlgItemText(window, ID_TEXT, text);
        SetDlgItemText(window, IDOK, "&Copy the code");
    }
    SetFocus(GetDlgItem(window, IDOK));
}

static LRESULT CALLBACK procedure(HWND handle, UINT message, WPARAM w, LPARAM l)
{
    switch (message) {
    case WM_COMMAND:
        if (LOWORD(w) == IDCANCEL) {
            DestroyWindow(handle);
        } else if (LOWORD(w) == IDOK) {
            press();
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

static HWND add(const char *kind, const char *text, DWORD more, DWORD style, int id, int x, int y,
                int width, int height)
{
    HWND made = CreateWindowEx(more, kind, text, WS_CHILD | WS_VISIBLE | style, x, y, width, height,
                               window, (HMENU)id, GetModuleHandle(NULL), NULL);

    SendMessage(made, WM_SETFONT, (WPARAM)font, FALSE);
    return made;
}

int vcu_report_window(HINSTANCE instance)
{
    WNDCLASS c;
    MSG m;
    RECT r;
    HWND box;
    char text[400];

    if (!read_report()) {
        MessageBox(NULL, "There is no VCREPORT.TXT here. Press \"Send report\" in the VelocityCore "
                   "panel, which makes it.", TITLE, MB_ICONSTOP);
        return 1;
    }
    memset(&c, 0, sizeof c);
    c.lpfnWndProc = procedure;
    c.hInstance = instance;
    c.hIcon = LoadIcon(instance, MAKEINTRESOURCE(1));
    c.hCursor = LoadCursor(NULL, IDC_ARROW);
    c.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
    c.lpszClassName = "VelocityCoreReport";
    if (!RegisterClass(&c)) {
        return 1;
    }
    font = (HFONT)GetStockObject(DEFAULT_GUI_FONT);
    SetRect(&r, 0, 0, WIDTH, 374);
    AdjustWindowRect(&r, WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU, FALSE);
    window = CreateWindow(c.lpszClassName, TITLE, WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU,
                          CW_USEDEFAULT, CW_USEDEFAULT, r.right - r.left, r.bottom - r.top, NULL,
                          NULL, instance, NULL);
    if (!window) {
        return 1;
    }
    sprintf(text, "This sends the report below, and what you write under it, to %s. Only the "
            "developers can read it. The report has no names, files or addresses of yours. The "
            "connection is not encrypted.", vcu_server);
    add("STATIC", text, 0, SS_NOPREFIX, ID_TEXT, 12, 10, WIDTH - 24, 58);
    box = add("EDIT", "", WS_EX_CLIENTEDGE, WS_VSCROLL | WS_HSCROLL | WS_TABSTOP | ES_MULTILINE |
              ES_READONLY | ES_AUTOHSCROLL, ID_REPORT, 12, 70, WIDTH - 24, 160);
    SendMessage(box, EM_SETLIMITTEXT, 0, 0); /* the most it can: 30,000 is usual */
    SetWindowText(box, report);
    add("STATIC", "&What happened? You need not write anything. Leave out private details.", 0, 0,
        ID_ASK, 12, 238, WIDTH - 24, 16);
    box = add("EDIT", "", WS_EX_CLIENTEDGE, WS_VSCROLL | WS_TABSTOP | ES_MULTILINE | ES_WANTRETURN |
              ES_AUTOVSCROLL, ID_WORDS, 12, 256, WIDTH - 24, 72);
    SendMessage(box, EM_SETLIMITTEXT, WORDS_MOST, 0);
    add("BUTTON", "&Send report", 0, WS_TABSTOP | BS_DEFPUSHBUTTON, IDOK, 12, 338, 120, 24);
    add("BUTTON", "Close", 0, WS_TABSTOP | BS_PUSHBUTTON, IDCANCEL, WIDTH - 102, 338, 90, 24);
    /* Twice: the first call in a program does what its starter asked for. */
    ShowWindow(window, SW_SHOWNORMAL);
    ShowWindow(window, SW_SHOWNORMAL);
    SetForegroundWindow(window);
    SetFocus(GetDlgItem(window, ID_WORDS));
    while (GetMessage(&m, NULL, 0, 0) > 0) {
        if (!IsDialogMessage(window, &m)) {
            TranslateMessage(&m);
            DispatchMessage(&m);
        }
    }
    return 0;
}

#ifdef VC_TEST_UPDATES
int vcu_report_quiet(void)
{
    strcpy(words, "A test & nothing more.\r\nSecond line");
    if (!read_report()) {
        strcpy(problem, "There is no VCREPORT.TXT here.");
    } else {
        send_report();
    }
    log_result();
    return problem[0] != 0;
}
#endif
