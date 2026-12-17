/*
 * Page tables for the workers. Windows' own are never used: a worker can reach
 * only what is put in here. Runs on core 0.
 */
#include "cores.h"

/* A space is three pages: the directory the processor reads, then the linear
 * address and the handle of each page table. */
#define TABLES 1024
#define HANDLES 2048

int velcore_space_create(struct velcore_space *space)
{
    space->directory = (vc_u32 *)velcore_allocate(3, 0xFFFFFul, &space->physical,
                                                  &space->handle);
    return space->directory != 0;
}

void velcore_space_destroy(struct velcore_space *space)
{
    vc_u32 i;

    if (!space->directory) {
        return;
    }
    for (i = 0; i < 1024; i++) {
        if (space->directory[i]) {
            velcore_free(space->directory[HANDLES + i]);
        }
    }
    velcore_free(space->handle);
    space->directory = 0;
}

int velcore_space_map(struct velcore_space *space, vc_u32 linear, vc_u32 physical,
                      vc_u32 bits)
{
    vc_u32 slot = linear >> 22;

    if (!space->directory[slot]) {
        vc_u32 at;
        vc_u32 handle;
        vc_u32 table = velcore_allocate(1, 0xFFFFFul, &at, &handle);

        if (!table) {
            return 0;
        }
        space->directory[TABLES + slot] = table;
        space->directory[HANDLES + slot] = handle;
        /* Each page decides for itself whether ring 3 may use it. */
        space->directory[slot] = (at & 0xFFFFF000ul) | 7;
    }
    ((vc_u32 *)space->directory[TABLES + slot])[(linear >> 12) & 1023] =
        (physical & 0xFFFFF000ul) | (bits & (SPACE_WRITE | SPACE_USER | SPACE_CACHE_BITS)) | 1;
    return 1;
}

void velcore_space_unmap(struct velcore_space *space, vc_u32 linear)
{
    vc_u32 slot = linear >> 22;

    if (space->directory && space->directory[slot]) {
        ((vc_u32 *)space->directory[TABLES + slot])[(linear >> 12) & 1023] = 0;
    }
}

int velcore_space_mirror(struct velcore_space *space, vc_u32 linear, vc_u32 pages,
                         vc_u32 bits)
{
    vc_u32 i;

    for (i = 0; i < pages; i++) {
        vc_u32 entry = 0;

        if (!velcore_page_entries((linear >> 12) + i, 1, &entry) || !(entry & 1) ||
            !velcore_space_map(space, linear + i * 4096, entry, bits)) {
            while (i--) {
                velcore_space_unmap(space, linear + i * 4096);
            }
            return 0;
        }
    }
    return 1;
}
