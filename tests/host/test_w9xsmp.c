/* Host tests for src/common/w9xsmp.c. */
#include <stdio.h>
#include <string.h>

#include "velocitycore/w9xsmp.h"

static int failures;
static int checks;

#define CHECK(condition) \
    do { \
        checks++; \
        if (!(condition)) { \
            failures++; \
            printf("FAIL line %d: %s\n", __LINE__, #condition); \
        } \
    } while (0)

#define DOS_END 0xA0000ul
#define REGION 0x7000ul
#define MAILBOX 0x4000ul

static vc_u8 low[DOS_END];
static int bad_reads;         /* past DOS memory, or more than a page */
static vc_u32 hole = DOS_END; /* a page that cannot be read */

static int read_memory(vc_u32 address, void *out, vc_u32 bytes)
{
    if (bytes > 4096 || address >= DOS_END || bytes > DOS_END - address) {
        bad_reads++;
        return 0;
    }
    if (address >> 12 == hole >> 12) {
        return 0;
    }
    memcpy(out, low + address, bytes);
    return 1;
}

static void put32(vc_u32 at, vc_u32 value)
{
    low[at] = (vc_u8)value;
    low[at + 1] = (vc_u8)(value >> 8);
    low[at + 2] = (vc_u8)(value >> 16);
    low[at + 3] = (vc_u8)(value >> 24);
}

/* A block as HOST.COM leaves it: `cores` cores, all with this status. */
static void put_block(vc_u32 region, vc_u32 command, vc_u32 cores, vc_u32 status)
{
    vc_u32 box = region + MAILBOX;
    vc_u32 i;

    put32(box, 0x50430098ul);
    put32(box + 4, command);
    put32(box + 0x10, cores);
    put32(box + 0x18, region);
    for (i = 0; i < cores && i < 4; i++) {
        put32(box + 0x200 * (i + 1) + 0x10, status);
    }
}

static void start_again(void)
{
    memset(low, 0, sizeof low);
    hole = DOS_END;
}

static void test_none(void)
{
    start_again();
    CHECK(vc_find_w9xsmp(read_memory) == 0);
    memset(low, 0xFF, sizeof low);
    CHECK(vc_find_w9xsmp(read_memory) == 0);
}

static void test_valid(void)
{
    vc_u32 cores;
    vc_u32 command;

    for (cores = 1; cores <= 4; cores++) {
        start_again();
        put_block(0x89000ul, 2, cores, 1);
        CHECK(vc_find_w9xsmp(read_memory) == 0x89000ul);
        CHECK(vc_w9xsmp_holds(read_memory, 0x89000ul));
    }
    for (command = 0; command <= 5; command++) { /* 3, stop: they still run */
        start_again();
        put_block(0x89000ul, command, 3, 1);
        CHECK(vc_find_w9xsmp(read_memory) == 0x89000ul);
    }
    /* The first and the last place it can be. */
    start_again();
    put_block(0x1000ul, 5, 3, 1);
    CHECK(vc_find_w9xsmp(read_memory) == 0x1000ul);
    start_again();
    put_block(DOS_END - REGION, 5, 3, 1);
    CHECK(vc_find_w9xsmp(read_memory) == DOS_END - REGION);
}

static void test_not_a_block(void)
{
    /* Copied, or left in memory that is used for something else now. */
    start_again();
    put_block(0x89000ul, 2, 3, 1);
    put32(0x89000ul + MAILBOX + 0x18, 0x88000ul);
    CHECK(vc_find_w9xsmp(read_memory) == 0);

    start_again();
    put_block(0x89000ul, 2, 0, 1);
    CHECK(vc_find_w9xsmp(read_memory) == 0);
    put_block(0x89000ul, 2, 5, 1);
    CHECK(vc_find_w9xsmp(read_memory) == 0);
    put_block(0x89000ul, 2, 0xFFFFFFFFul, 1);
    CHECK(vc_find_w9xsmp(read_memory) == 0);

    start_again();
    put_block(0x89000ul, 2, 3, 1);
    put32(0x89000ul + MAILBOX, 0x50430097ul);
    CHECK(vc_find_w9xsmp(read_memory) == 0);

    /* It would not fit below A0000h. */
    start_again();
    put_block(DOS_END - REGION + 0x1000ul, 2, 3, 1);
    CHECK(vc_find_w9xsmp(read_memory) == 0);
}

static void test_stopped(void)
{
    vc_u32 box = 0x89000ul + MAILBOX;

    start_again();
    put_block(0x89000ul, 3, 3, 2);
    CHECK(vc_find_w9xsmp(read_memory) == 0);
    CHECK(!vc_w9xsmp_holds(read_memory, 0x89000ul));

    put32(box + 0x200 * 3 + 0x10, 1); /* the last one has not stopped */
    CHECK(vc_find_w9xsmp(read_memory) == 0x89000ul);
    put32(box + 0x200 * 3 + 0x10, 0x800Eul); /* or it faulted before that */
    CHECK(vc_find_w9xsmp(read_memory) == 0x89000ul);

    put_block(0x89000ul, 2, 3, 2); /* done, but nobody told them to stop */
    CHECK(vc_find_w9xsmp(read_memory) == 0x89000ul);

    /* Stopped after it was found. */
    put_block(0x89000ul, 5, 3, 1);
    CHECK(vc_w9xsmp_holds(read_memory, 0x89000ul));
    put_block(0x89000ul, 3, 3, 2);
    CHECK(!vc_w9xsmp_holds(read_memory, 0x89000ul));

    /* An old one that stopped does not hide one in use. */
    put_block(0x20000ul, 3, 3, 2);
    put_block(0x89000ul, 5, 3, 1);
    CHECK(vc_find_w9xsmp(read_memory) == 0x89000ul);
}

static void test_unreadable(void)
{
    start_again();
    put_block(0x89000ul, 5, 3, 1);
    hole = 0x30000ul; /* elsewhere: the search goes on */
    CHECK(vc_find_w9xsmp(read_memory) == 0x89000ul);
    hole = 0x89000ul + MAILBOX;
    CHECK(vc_find_w9xsmp(read_memory) == 0);
}

int main(void)
{
    test_none();
    test_valid();
    test_not_a_block();
    test_stopped();
    test_unreadable();
    CHECK(bad_reads == 0);
    printf("w9xsmp: %d checks, %d failed\n", checks, failures);
    return failures != 0;
}
