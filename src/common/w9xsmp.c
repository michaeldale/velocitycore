/*
 * Finds the block w9xSMP leaves in DOS memory. See w9xsmp.h.
 *
 * The layout is a fact read from w9xSMP's source/src/common/mailbox.inc
 * (b697804, 24 Dec 2026): 7000h bytes on a page boundary below A0000h, with
 * the header at 4000h and a record for each core after it.
 */
#include "velocitycore/w9xsmp.h"

#define DOS_END 0xA0000ul
#define REGION_BYTES 0x7000ul
#define HEADER 0x4000ul
#define HEADER_WORDS 7
#define HEADER_MAGIC 0  /* the words of the header that are looked at */
#define HEADER_COMMAND 1
#define HEADER_CORES 4
#define HEADER_REGION 6 /* the block's own physical address */
#define CORE_BYTES 0x200ul
#define CORE_STATUS 0x10ul

#define MAGIC 0x50430098ul
#define MOST_CORES 4ul
#define COMMAND_STOP 3ul
#define STATUS_DONE 2ul /* the core halts right after it writes this */

/*
 * The magic alone could be a copy, or left in memory used for something else
 * since. The heartbeats are not asked: whether a core counts while it draws
 * has not been checked, and a wrong "free" would stop a game's cores.
 */
int vc_w9xsmp_holds(vc_read_fn read, vc_u32 region)
{
    vc_u32 header[HEADER_WORDS];
    vc_u32 status;
    vc_u32 i;

    if (!read(region + HEADER, header, sizeof header) || header[HEADER_MAGIC] != MAGIC ||
        header[HEADER_REGION] != region || header[HEADER_CORES] == 0 ||
        header[HEADER_CORES] > MOST_CORES) {
        return 0;
    }
    if (header[HEADER_COMMAND] != COMMAND_STOP) {
        return 1;
    }
    for (i = 0; i < header[HEADER_CORES]; i++) {
        if (!read(region + HEADER + CORE_BYTES * (i + 1) + CORE_STATUS, &status,
                  sizeof status) || status != STATUS_DONE) {
            return 1; /* told to stop, but this one has not said that it did */
        }
    }
    return 0;
}

/* Page 0 has the interrupt table, so 0 can mean that there is none. */
vc_u32 vc_find_w9xsmp(vc_read_fn read)
{
    vc_u32 region;

    for (region = 0x1000ul; region <= DOS_END - REGION_BYTES; region += 0x1000ul) {
        if (vc_w9xsmp_holds(read, region)) {
            return region;
        }
    }
    return 0;
}
