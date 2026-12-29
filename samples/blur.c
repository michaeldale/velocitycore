/*
 * BLUR.EXE: an image filter with vcParallelFor, the shortest way to use the
 * other cores.
 *   BLUR IN.BMP OUT.BMP   blurs a 24-bit picture
 *   BLUR                  makes a picture of its own and writes BLUR.BMP
 *
 * blur_row makes one row. filter hands all the rows out, to this processor and
 * to every other core there is. Without VelocityCore the same call does them
 * all here. main then does the work again with one core, to compare.
 * Exit code 0: both gave the same picture.
 *
 * Build: BUILDWAT.BAT with Open Watcom, BUILDGCC.BAT with MinGW, or
 *   wcl386 -bt=nt -l=nt -s -i=..\include blur.c ..\lib\velcore.lib
 * -s matters: a stack check does not work on another core.
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <string.h>

#include "velocitycore/velcore.h"

#define REACH 4 /* pixels to each side */

/* What a row needs. A static, so it is part of the module, which vcOpen let
 * the cores use. A local variable of main would not be: that is the stack. */
struct image {
    const vc_u8 *from; /* the pixels are in memory from vcAlloc */
    vc_u8 *to;
    long width;
    long height;
    long stride; /* bytes from one row to the next */
};
static struct image image;

/* ---- this code runs on every core ---- */

/*
 * Row `index` of the result. It reads other rows of `from`, but writes only its
 * own row of `to`, so the rows can be made in any order, by any core. No Windows
 * calls and no C library.
 */
static void __cdecl blur_row(void *arg, vc_u32 index)
{
    const struct image *m = (const struct image *)arg;
    vc_u8 *to = m->to + index * m->stride;
    long x;

    for (x = 0; x < m->width; x++) {
        vc_u32 sum[3];
        vc_u32 count = 0;
        long ny;
        long nx;

        sum[0] = sum[1] = sum[2] = 0;
        for (ny = (long)index - REACH; ny <= (long)index + REACH; ny++) {
            if (ny < 0 || ny >= m->height) {
                continue;
            }
            for (nx = x - REACH; nx <= x + REACH; nx++) {
                const vc_u8 *p = m->from + ny * m->stride + nx * 3;

                if (nx < 0 || nx >= m->width) {
                    continue;
                }
                sum[0] += p[0];
                sum[1] += p[1];
                sum[2] += p[2];
                count++;
            }
        }
        to[x * 3] = (vc_u8)(sum[0] / count);
        to[x * 3 + 1] = (vc_u8)(sum[1] / count);
        to[x * 3 + 2] = (vc_u8)(sum[2] / count);
    }
}

/* ---- the normal processor ---- */

static void filter(VC_CLIENT *vc)
{
    long y;

    if (vcParallelFor(vc, blur_row, &image, image.height, 0, 0) != VC_DONE) {
        /* A core was lost, for example because the computer went to sleep. Which
         * rows are missing is not known, so all are done again, here. */
        for (y = 0; y < image.height; y++) {
            blur_row(&image, y);
        }
    }
}

/* Reads the headers and leaves the file at the pixels. 1: it can be used. */
static int read_headers(FILE *file, BITMAPFILEHEADER *head, BITMAPINFOHEADER *info)
{
    return fread(head, sizeof *head, 1, file) == 1 && fread(info, sizeof *info, 1, file) == 1 &&
           head->bfType == 0x4D42 && info->biBitCount == 24 && info->biCompression == BI_RGB &&
           info->biWidth > 0 && info->biWidth <= 8192 && info->biHeight > 0 &&
           info->biHeight <= 8192 && fseek(file, head->bfOffBits, SEEK_SET) == 0;
}

static void make_headers(BITMAPFILEHEADER *head, BITMAPINFOHEADER *info, long width, long height)
{
    memset(head, 0, sizeof *head);
    memset(info, 0, sizeof *info);
    info->biSize = sizeof *info;
    info->biWidth = width;
    info->biHeight = height;
    info->biPlanes = 1;
    info->biBitCount = 24;
    head->bfType = 0x4D42;
    head->bfOffBits = sizeof *head + sizeof *info;
    head->bfSize = head->bfOffBits + ((width * 3 + 3) & ~3) * height;
}

static void make_picture(vc_u8 *to, long width, long height, long stride)
{
    long x;
    long y;

    for (y = 0; y < height; y++) {
        for (x = 0; x < width; x++) {
            to[y * stride + x * 3] = (vc_u8)((x ^ y) & 32 ? 255 : 0);
            to[y * stride + x * 3 + 1] = (vc_u8)(x * y >> 6);
            to[y * stride + x * 3 + 2] = (vc_u8)(x + y);
        }
    }
}

int main(int argc, char **argv)
{
    BITMAPFILEHEADER head;
    BITMAPINFOHEADER info;
    VC_CLIENT *vc;
    VC_INFO what;
    FILE *file = NULL;
    vc_u8 *pixels;
    vc_u8 *again;
    vc_u32 bytes;
    DWORD began;
    DWORD shared;
    DWORD alone;
    long y;
    int same;

    if (argc == 3) {
        file = fopen(argv[1], "rb");
        if (!file || !read_headers(file, &head, &info)) {
            printf("%s is not a 24-bit BMP file this can read\n", argv[1]);
            return 2;
        }
    } else {
        make_headers(&head, &info, 640, 480);
    }
    vc = vcOpen(VC_API_VERSION); /* works without VelocityCore too */
    if (!vc) {
        printf("vcOpen failed\n");
        return 2;
    }
    memset(&what, 0, sizeof what);
    what.bytes = sizeof what;
    vcGetInfo(vc, &what);

    image.width = info.biWidth;
    image.height = info.biHeight;
    image.stride = (image.width * 3 + 3) & ~3;
    bytes = image.stride * image.height;
    pixels = (vc_u8 *)vcAlloc(vc, bytes);
    image.to = (vc_u8 *)vcAlloc(vc, bytes);
    again = (vc_u8 *)vcAlloc(vc, bytes);
    if (!pixels || !image.to || !again) {
        printf("not enough memory\n");
        return 2;
    }
    memset(image.to, 0, bytes); /* the bytes at the end of a row are not written */
    memset(again, 0, bytes);
    image.from = pixels;
    if (!file) {
        make_picture(pixels, image.width, image.height, image.stride);
    } else if (fread(pixels, bytes, 1, file) != 1) {
        printf("%s is too short\n", argv[1]);
        return 2;
    } else {
        fclose(file);
    }

    began = GetTickCount();
    filter(vc);
    shared = GetTickCount() - began;

    file = fopen(argc == 3 ? argv[2] : "BLUR.BMP", "wb");
    make_headers(&head, &info, image.width, image.height);
    if (!file || fwrite(&head, sizeof head, 1, file) != 1 ||
        fwrite(&info, sizeof info, 1, file) != 1 || fwrite(image.to, bytes, 1, file) != 1 ||
        fclose(file) != 0) {
        printf("the picture could not be written\n");
        return 2;
    }

    pixels = image.to;
    image.to = again;
    began = GetTickCount();
    for (y = 0; y < image.height; y++) {
        blur_row(&image, y);
    }
    alone = GetTickCount() - began;
    same = memcmp(pixels, again, bytes) == 0;
    printf("%ld x %ld, %lu other cores: %lu ms. One core: %lu ms. %s\n", image.width, image.height,
           what.workers, shared, alone, same ? "The same picture" : "THE PICTURES DIFFER");
    vcClose(vc); /* frees the memory too */
    return same ? 0 : 1;
}
