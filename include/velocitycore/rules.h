#ifndef VELOCITYCORE_RULES_H
#define VELOCITYCORE_RULES_H

#include "velocitycore/types.h"

/*
 * Which job runs next, and what memory a client may register. Plain C, so the
 * host tests run the same code as the driver and the workers.
 */

#define VC_MAX_CLIENTS 16
#define VC_MAX_JOBS 32 /* for each client, waiting or running */

/* Jobs waiting for a worker: one line for each client. All zeros is empty.
 * The caller holds a lock. */
struct vc_queues {
    vc_u32 next_client; /* whose turn it is */
    vc_u32 waiting;     /* in all lines together */
    struct {
        vc_u32 count;
        struct {
            vc_u32 slot;
            vc_u32 needs;
        } entry[VC_MAX_JOBS];
    } line[VC_MAX_CLIENTS];
};

/* Adds a job at the end of its client's line. 0: the line is full. */
int vc_queue_put(struct vc_queues *queues, vc_u32 client, vc_u32 slot, vc_u32 needs);

/*
 * Takes the next job a worker with these features can run. Clients take turns,
 * so one with many jobs does not hold up the others. Within a client the oldest
 * goes first; one this worker cannot run is passed over. 0: nothing to do.
 */
int vc_queue_take(struct vc_queues *queues, vc_u32 features, vc_u32 *client,
                  vc_u32 *slot);

/* Takes one job out of the line. 0: it was not waiting. */
int vc_queue_remove(struct vc_queues *queues, vc_u32 client, vc_u32 slot);

/* How many of the running workers core threads may hold. One stays free for
 * jobs when there are two or more. */
vc_u32 vc_threads_allowed(vc_u32 workers);

#define VC_RANGE_OK 0u
#define VC_RANGE_EMPTY 1u   /* no bytes, or more than fits in the address space */
#define VC_RANGE_LARGE 2u
#define VC_RANGE_PLACE 3u   /* no client has memory of its own there */
#define VC_RANGE_DEVICE 4u  /* allowed only if it is a card's memory */

#define VC_LARGEST_RANGE 0x10000000ul /* 256 MB, a large graphics card aperture */

/*
 * Checks a range and gives its pages. A program may register its own memory and
 * the memory Windows 9x shares between programs, from 4 MB to 3 GB. Above that
 * is system memory, for VxDs. Graphics memory is mapped there too, and programs
 * that draw get its address from DirectDraw, so that much is allowed.
 */
vc_u32 vc_check_range(vc_u32 address, vc_u32 bytes, int vxd, vc_u32 *first_page,
                      vc_u32 *pages);

/* How the processor caches physical memory: its MTRRs. Intel SDM vol. 3,
 * "Memory Type Range Registers". */
#define VC_MAX_TYPE_RANGES 16
struct vc_memory_types {
    vc_u32 standard; /* MSR 2FFh, the low half: the type of what no range covers */
    vc_u32 ranges;
    vc_u32 range[VC_MAX_TYPE_RANGES][4]; /* base low, base high, mask low, mask high */
};

/*
 * Is this physical page a card's, and not the computer's memory? Memory is
 * cached, a card's is not. The address alone does not tell: the BIOS of a PC
 * with much memory lets it reach to 3 GB and more, and Windows 98 can have all
 * of its own above 2 GB (seen on an i5-4570). Below 2 GB the answer is no.
 */
int vc_is_card_memory(vc_u32 physical, const struct vc_memory_types *types);

#endif
