/*
 * VCDEMO.EXE: a small program that uses VelocityCore. It draws a moving picture
 * in a window, in three ways, and shows how many pictures a second each gives.
 *   keys 1, 2, 3    one core; jobs; core threads
 *   VCDEMO /check   draws the same pictures in each way, compares them byte for
 *                   byte, writes VCDEMO.TXT and ends. Exit code 0: all equal
 *
 * Read draw_rows, then draw_with_jobs (the easy way) and draw_with_threads (less
 * cost for each picture). There is no separate code for a machine without
 * VelocityCore: the same calls then do the work on the normal processor.
 *
 * Build: BUILDWAT.BAT with Open Watcom, BUILDGCC.BAT with MinGW, or
 *   wcl386 -bt=nt -l=nt_win -s -i=..\include vcdemo.c ..\lib\velcore.lib
 * -s matters: a stack check does not work on another core.
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <string.h>

#include "velocitycore/velcore.h"

#define WIDTH 320
#define HEIGHT 240
#define ROWS_AT_ONCE 8
#define ROUND 64 /* pictures until they repeat */
#define DEEP 1000 /* raise it to give the cores more to do */

/* All that the drawing needs. It is in memory from vcAlloc, so every core sees
 * it. The pixels are Windows' own (a DIB section), so they are registered. */
struct picture {
    vc_u32 *pixels;
    long cx, cy;                   /* changes from picture to picture */
    volatile vc_u32 next_row;      /* the next rows nobody has taken yet */
    volatile vc_u32 number;        /* which picture is wanted, for core threads */
    volatile vc_u32 done[VC_INFO_WORKERS]; /* which one each has finished */
};

static VC_CLIENT *vc;
static VC_INFO info;
static struct picture *picture;
static HBITMAP bitmap;
static vc_u32 *screen_pixels;
static VC_THREAD *threads[VC_INFO_WORKERS];
static vc_u32 thread_count;
static int way = 1;
static int lost; /* times the work of a core had to be done again */

/* ---- this code runs on every core ---- */

/*
 * Takes rows until there are none left. It uses only its argument, its own
 * stack, and memory every core can reach: no Windows calls, no C library.
 */
static void draw_rows(struct picture *p)
{
    vc_u32 row;

    while ((row = vcAdd(&p->next_row, ROWS_AT_ONCE)) < HEIGHT) {
        vc_u32 end = row + ROWS_AT_ONCE;

        for (; row < end; row++) {
            vc_u32 *out = p->pixels + row * WIDTH;
            long x;

            for (x = 0; x < WIDTH; x++) { /* a Julia set, in whole numbers */
                long a = (x - WIDTH / 2) * 40;
                long b = ((long)row - HEIGHT / 2) * 40;
                vc_u32 n;

                for (n = 0; n < DEEP; n++) {
                    long aa = (a * a) >> 12;
                    long bb = (b * b) >> 12;

                    if (aa + bb > 4 * 4096) {
                        break;
                    }
                    b = ((a * b) >> 11) + p->cy;
                    a = aa - bb + p->cx;
                }
                n &= 63;
                out[x] = (n * 4) | ((n * 3) << 8) | ((n * 2 + 32) << 16);
            }
        }
    }
}

/* One job for each worker. It is the same job: they share the rows out. */
static void __cdecl row_job(void *arg)
{
    draw_rows((struct picture *)arg);
}

/* A core thread keeps its core and waits for the next picture. */
static void __cdecl row_thread(VC_THREAD *self, void *arg)
{
    struct picture *p = picture;
    vc_u32 me = (vc_u32)arg;

    while (vcThreadWait(self)) {
        /* Look each time: several signals can arrive as one. */
        while (p->done[me] != p->number) {
            vc_u32 wanted = p->number;

            draw_rows(p);
            p->done[me] = wanted;
        }
    }
}

/* ---- three ways to draw one picture ---- */

static void draw_with_one_core(void)
{
    picture->next_row = 0;
    draw_rows(picture);
}

static void draw_with_jobs(void)
{
    VC_JOB job[VC_INFO_WORKERS];
    vc_u32 i;
    int again = 0;

    picture->next_row = 0;
    for (i = 0; i < info.workers; i++) {
        memset(&job[i], 0, sizeof job[i]);
        job[i].fn = row_job;
        job[i].arg = picture;
        vcSubmit(vc, &job[i]);
    }
    draw_rows(picture); /* this processor does its share */
    for (i = 0; i < info.workers; i++) {
        if (vcWait(vc, &job[i], 5000) == VC_PENDING) {
            vcCancel(vc, &job[i]);
        }
        again |= job[i].result != VC_DONE;
    }
    if (again) { /* for example, the computer went to sleep in between */
        lost++;
        draw_with_one_core();
    }
}

static void stop_threads(void)
{
    while (thread_count) {
        vcThreadStop(threads[--thread_count], 2000);
    }
}

static void start_threads(void)
{
    vc_u32 i;

    for (i = 0; i < info.workers; i++) {
        picture->done[i] = picture->number;
        threads[i] = vcThreadStart(vc, row_thread, (void *)i, 0);
        if (!threads[i]) {
            break; /* one core always stays free for jobs, if there are two */
        }
        thread_count++;
    }
}

static void draw_with_threads(void)
{
    vc_u32 i;
    int again = 0;

    if (!thread_count) {
        start_threads();
    }
    picture->next_row = 0;
    picture->number++;
    for (i = 0; i < thread_count; i++) {
        vcThreadSignal(threads[i]);
    }
    draw_rows(picture);
    for (i = 0; i < thread_count; i++) {
        DWORD began = GetTickCount();

        while (picture->done[i] != picture->number && !again) {
            if (vcThreadResult(threads[i]) != VC_PENDING || GetTickCount() - began > 5000) {
                again = 1;
            }
            vcRelax();
        }
    }
    if (again) { /* start afresh with the next picture */
        lost++;
        stop_threads();
        draw_with_one_core();
    }
}

static void draw(int how, vc_u32 moment)
{
    static const short wave[16] = { 0, 12, 23, 30, 32, 30, 23, 12, 0, -12, -23, -30, -32,
                                    -30, -23, -12 };

    picture->cx = -3000 + wave[moment / 4 % 16] * 8 + (long)(moment % 4) * 16;
    picture->cy = 800 + wave[(moment / 4 + 4) % 16] * 12;
    if (how != 3) {
        stop_threads(); /* give the cores back */
    }
    if (how == 1) {
        draw_with_one_core();
    } else if (how == 2) {
        draw_with_jobs();
    } else {
        draw_with_threads();
    }
}

/* ---- starting and stopping ---- */

static int begin(void)
{
    BITMAPINFO b;

    vc = vcOpen(VC_API_VERSION); /* works without the driver as well */
    if (!vc) {
        return 0;
    }
    memset(&info, 0, sizeof info);
    info.bytes = sizeof info;
    vcGetInfo(vc, &info);
    memset(&b, 0, sizeof b);
    b.bmiHeader.biSize = sizeof b.bmiHeader;
    b.bmiHeader.biWidth = WIDTH;
    b.bmiHeader.biHeight = -HEIGHT;
    b.bmiHeader.biPlanes = 1;
    b.bmiHeader.biBitCount = 32;
    bitmap = CreateDIBSection(NULL, &b, DIB_RGB_COLORS, (void **)&screen_pixels, NULL, 0);
    picture = (struct picture *)vcAlloc(vc, sizeof *picture);
    if (!bitmap || !picture || !vcRegister(vc, screen_pixels, WIDTH * HEIGHT * 4)) {
        return 0;
    }
    memset(picture, 0, sizeof *picture);
    picture->pixels = screen_pixels;
    return 1;
}

static void end(void)
{
    stop_threads();
    vcUnregister(vc, screen_pixels); /* before the memory goes away */
    vcFree(vc, picture);
    vcClose(vc);
    DeleteObject(bitmap);
}

static int check(void)
{
    static vc_u32 right[WIDTH * HEIGHT];
    FILE *f = fopen("VCDEMO.TXT", "w");
    DWORD spent[4];
    int wrong[4];
    vc_u32 moment;
    int how;

    if (!f) {
        return 1;
    }
    memset(spent, 0, sizeof spent);
    memset(wrong, 0, sizeof wrong);
    for (how = 2; how <= 3; how++) {
        for (moment = 0; moment < 100; moment++) {
            DWORD began = GetTickCount();

            draw(1, moment);
            spent[1] += GetTickCount() - began;
            memcpy(right, screen_pixels, sizeof right);
            memset(screen_pixels, 0, sizeof right);
            if (how == 3 && moment % 10 == 0) {
                draw(3, moment); /* not counted: it starts the threads */
                memset(screen_pixels, 0, sizeof right);
            }
            began = GetTickCount();
            draw(how, moment);
            spent[how] += GetTickCount() - began;
            wrong[how] += memcmp(right, screen_pixels, sizeof right) != 0;
        }
    }
    fprintf(f, "Extra cores: %lu (%s)\n", info.workers, vcReason(info.reason));
    fprintf(f, "One core: 200 pictures in %lu ms\n", spent[1]);
    fprintf(f, "Jobs: 100 pictures in %lu ms, %d wrong\n", spent[2], wrong[2]);
    fprintf(f, "Core threads: 100 pictures in %lu ms, %d wrong\n", spent[3], wrong[3]);
    fprintf(f, "Work done again: %d\n", lost);
    fprintf(f, "%s\n", wrong[2] || wrong[3] ? "FAILED" : "PASSED");
    fclose(f);
    return wrong[2] || wrong[3];
}

/* ---- the window ---- */

static LRESULT CALLBACK procedure(HWND window, UINT message, WPARAM w, LPARAM l)
{
    if (message == WM_DESTROY) {
        PostQuitMessage(0);
        return 0;
    }
    if (message == WM_KEYDOWN && w >= '1' && w <= '3') {
        way = (int)w - '0';
    }
    return DefWindowProc(window, message, w, l);
}

int PASCAL WinMain(HINSTANCE instance, HINSTANCE before, LPSTR line, int show)
{
    static const char *const names[] = { "", "one core", "jobs", "core threads" };
    WNDCLASS c;
    HWND window;
    HDC dc;
    HDC from;
    MSG m;
    RECT r;
    DWORD since = GetTickCount();
    vc_u32 pictures = 0;
    vc_u32 moment = 0;
    char title[120];
    int timed = 0; /* which way the pictures counted so far were drawn */

    before = before;
    if (!begin()) {
        MessageBox(NULL, "Not enough memory.", "VelocityCore demo", MB_ICONSTOP);
        return 1;
    }
    if (strstr(line, "/check")) {
        int failed = check();

        end();
        return failed;
    }
    memset(&c, 0, sizeof c);
    c.lpfnWndProc = procedure;
    c.hInstance = instance;
    c.hIcon = LoadIcon(instance, MAKEINTRESOURCE(1));
    c.hCursor = LoadCursor(NULL, IDC_ARROW);
    c.lpszClassName = "VelocityCoreDemo";
    RegisterClass(&c);
    SetRect(&r, 0, 0, WIDTH, HEIGHT);
    AdjustWindowRect(&r, WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU, FALSE);
    window = CreateWindow("VelocityCoreDemo", "VelocityCore demo",
                          WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU, CW_USEDEFAULT,
                          CW_USEDEFAULT, r.right - r.left, r.bottom - r.top, NULL, NULL,
                          instance, NULL);
    ShowWindow(window, show);
    for (;;) {
        while (PeekMessage(&m, NULL, 0, 0, PM_REMOVE)) {
            if (m.message == WM_QUIT) {
                end();
                return 0;
            }
            TranslateMessage(&m);
            DispatchMessage(&m);
        }
        if (timed != way) { /* start counting afresh */
            timed = way;
            pictures = 0;
            since = GetTickCount();
            sprintf(title, "Keys 1 2 3: timing %s", names[way]);
            SetWindowText(window, title);
        }
        draw(way, moment++);
        dc = GetDC(window);
        from = CreateCompatibleDC(dc);
        {
            HGDIOBJ old = SelectObject(from, bitmap);

            BitBlt(dc, 0, 0, WIDTH, HEIGHT, from, 0, 0, SRCCOPY);
            GdiFlush(); /* Windows must be done before the cores draw again */
            SelectObject(from, old);
        }
        DeleteDC(from);
        ReleaseDC(window, dc);
        pictures++;
        /* Some pictures take far longer than others, and they repeat after
         * ROUND. Only whole rounds can be compared. */
        if (pictures == ROUND) {
            vc_u32 tenths = pictures * 10000 / (GetTickCount() - since);

            sprintf(title, "Keys 1 2 3: %lu.%lu a second, %s", tenths / 10, tenths % 10,
                    names[way]);
            SetWindowText(window, title);
            since = GetTickCount();
            pictures = 0;
        }
    }
}
