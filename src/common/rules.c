#include "velocitycore/rules.h"

int vc_queue_put(struct vc_queues *queues, vc_u32 client, vc_u32 slot, vc_u32 needs)
{
    vc_u32 at;

    if (client >= VC_MAX_CLIENTS || queues->line[client].count >= VC_MAX_JOBS) {
        return 0;
    }
    at = queues->line[client].count++;
    queues->line[client].entry[at].slot = slot;
    queues->line[client].entry[at].needs = needs;
    queues->waiting++;
    return 1;
}

static void take_out(struct vc_queues *queues, vc_u32 client, vc_u32 at)
{
    vc_u32 last = --queues->line[client].count;

    queues->waiting--;
    for (; at < last; at++) {
        queues->line[client].entry[at] = queues->line[client].entry[at + 1];
    }
}

int vc_queue_take(struct vc_queues *queues, vc_u32 features, vc_u32 *client,
                  vc_u32 *slot)
{
    vc_u32 turn;
    vc_u32 at;

    if (queues->waiting == 0) {
        return 0;
    }
    for (turn = 0; turn < VC_MAX_CLIENTS; turn++) {
        vc_u32 who = (queues->next_client + turn) % VC_MAX_CLIENTS;

        for (at = 0; at < queues->line[who].count; at++) {
            if ((queues->line[who].entry[at].needs & ~features) == 0) {
                *client = who;
                *slot = queues->line[who].entry[at].slot;
                take_out(queues, who, at);
                queues->next_client = (who + 1) % VC_MAX_CLIENTS;
                return 1;
            }
        }
    }
    return 0;
}

int vc_queue_remove(struct vc_queues *queues, vc_u32 client, vc_u32 slot)
{
    vc_u32 at;

    if (client >= VC_MAX_CLIENTS) {
        return 0;
    }
    for (at = 0; at < queues->line[client].count; at++) {
        if (queues->line[client].entry[at].slot == slot) {
            take_out(queues, client, at);
            return 1;
        }
    }
    return 0;
}

vc_u32 vc_threads_allowed(vc_u32 workers)
{
    return workers < 2 ? workers : workers - 1;
}

vc_u32 vc_check_range(vc_u32 address, vc_u32 bytes, int vxd, vc_u32 *first_page,
                      vc_u32 *pages)
{
    vc_u32 last = address + (bytes - 1);

    *first_page = 0;
    *pages = 0;
    if (bytes == 0 || last < address) {
        return VC_RANGE_EMPTY;
    }
    if (bytes > VC_LARGEST_RANGE) {
        return VC_RANGE_LARGE;
    }
    /* Below 4 MB is DOS memory, and the workers' startup page is there. The
     * last page tables hold the Windows page tables themselves. */
    if (address < 0x00400000ul || last >= 0xFF000000ul) {
        return VC_RANGE_PLACE;
    }
    *first_page = address >> 12;
    *pages = (last >> 12) - (address >> 12) + 1;
    return vxd || last < 0xC0000000ul ? VC_RANGE_OK : VC_RANGE_DEVICE;
}
