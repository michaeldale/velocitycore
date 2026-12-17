/* Host tests for src/common/rules.c. */
#include <stdio.h>
#include <string.h>

#include "velocitycore/rules.h"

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

static struct vc_queues queues;

/* Takes a job and gives client * 100 + slot, or -1. */
static int take(vc_u32 features)
{
    vc_u32 client;
    vc_u32 slot;

    return vc_queue_take(&queues, features, &client, &slot)
               ? (int)(client * 100 + slot) : -1;
}

static void test_order(void)
{
    memset(&queues, 0, sizeof queues);
    CHECK(take(0) == -1);
    CHECK(vc_queue_put(&queues, 2, 5, 0));
    CHECK(vc_queue_put(&queues, 2, 6, 0));
    CHECK(vc_queue_put(&queues, 2, 7, 0));
    CHECK(queues.waiting == 3);
    CHECK(take(0) == 205 && take(0) == 206 && take(0) == 207 && take(0) == -1);
    CHECK(queues.waiting == 0);
}

/* A busy client must not hold up the others. */
static void test_turns(void)
{
    vc_u32 i;

    memset(&queues, 0, sizeof queues);
    for (i = 0; i < 4; i++) {
        vc_queue_put(&queues, 0, i, 0);
    }
    CHECK(take(0) == 0);
    vc_queue_put(&queues, 15, 9, 0);
    vc_queue_put(&queues, 3, 1, 0);
    CHECK(take(0) == 301 && take(0) == 1509 && take(0) == 1 && take(0) == 2);
    vc_queue_put(&queues, 3, 2, 0);
    CHECK(take(0) == 302 && take(0) == 3 && take(0) == -1);
}

static void test_needs(void)
{
    memset(&queues, 0, sizeof queues);
    vc_queue_put(&queues, 1, 0, 4);
    vc_queue_put(&queues, 1, 1, 1);
    vc_queue_put(&queues, 1, 2, 0);
    CHECK(take(0) == 102);      /* passes over both it cannot run */
    CHECK(take(0) == -1 && queues.waiting == 2);
    CHECK(take(3) == 101);
    CHECK(take(7) == 100);
}

static void test_limits(void)
{
    vc_u32 i;

    memset(&queues, 0, sizeof queues);
    for (i = 0; i < VC_MAX_JOBS; i++) {
        CHECK(vc_queue_put(&queues, 7, i, 0));
    }
    CHECK(!vc_queue_put(&queues, 7, 99, 0) && queues.waiting == VC_MAX_JOBS);
    CHECK(!vc_queue_put(&queues, VC_MAX_CLIENTS, 0, 0));
    CHECK(vc_queue_remove(&queues, 7, 0) && !vc_queue_remove(&queues, 7, 0));
    CHECK(vc_queue_remove(&queues, 7, VC_MAX_JOBS - 1));
    CHECK(!vc_queue_remove(&queues, VC_MAX_CLIENTS, 0));
    CHECK(take(0) == 701 && queues.waiting == VC_MAX_JOBS - 3);

    CHECK(vc_threads_allowed(0) == 0 && vc_threads_allowed(1) == 1);
    CHECK(vc_threads_allowed(2) == 1 && vc_threads_allowed(3) == 2);
}

static void test_ranges(void)
{
    vc_u32 first;
    vc_u32 pages;

    CHECK(vc_check_range(0x401000ul, 1, 0, &first, &pages) == VC_RANGE_OK);
    CHECK(first == 0x401 && pages == 1);
    CHECK(vc_check_range(0x401FFFul, 2, 0, &first, &pages) == VC_RANGE_OK);
    CHECK(first == 0x401 && pages == 2);
    CHECK(vc_check_range(0x401000ul, 0x1000, 0, &first, &pages) == VC_RANGE_OK);
    CHECK(pages == 1);
    CHECK(vc_check_range(0x401000ul, 0, 0, &first, &pages) == VC_RANGE_EMPTY);
    CHECK(vc_check_range(0xFFFFF000ul, 0x2000, 1, &first, &pages) == VC_RANGE_EMPTY);
    CHECK(vc_check_range(0x401000ul, VC_LARGEST_RANGE + 1, 0, &first, &pages) ==
          VC_RANGE_LARGE);
    CHECK(vc_check_range(0x3FFFFFul, 2, 0, &first, &pages) == VC_RANGE_PLACE);
    CHECK(vc_check_range(0xBFFFF000ul, 0x1000, 0, &first, &pages) == VC_RANGE_OK);
    CHECK(vc_check_range(0xBFFFF000ul, 0x1001, 0, &first, &pages) == VC_RANGE_DEVICE);
    CHECK(vc_check_range(0xE1000000ul, 0x1000, 0, &first, &pages) == VC_RANGE_DEVICE);
    CHECK(first == 0xE1000 && pages == 1);
    CHECK(vc_check_range(0xC1000000ul, 0x1000, 1, &first, &pages) == VC_RANGE_OK);
    CHECK(vc_check_range(0xFF800000ul, 0x1000, 1, &first, &pages) == VC_RANGE_PLACE);
}

static void test_card_memory(void)
{
    /* As read on an i5-4570 (Dell, 8 GB or more) by VCSURVEY, 17 Dec 2026. */
    static const struct vc_memory_types dell = {
        0xC00, 8, {
            { 0x00000006ul, 0x0, 0x00000800ul, 0x7C }, { 0x00000006ul, 0x4, 0x00000800ul, 0x7E },
            { 0x00000006ul, 0x6, 0xE0000800ul, 0x7F }, { 0xE0000000ul, 0x0, 0xE0000800ul, 0x7F },
            { 0xDE000000ul, 0x0, 0xFE000800ul, 0x7F }, { 0xDD000000ul, 0x0, 0xFF000800ul, 0x7F },
            { 0x1F000000ul, 0x6, 0xFF000800ul, 0x7F }, { 0x1EE00000ul, 0x6, 0xFFE00800ul, 0x7F }
        }
    };
    /* Everything cached but a hole for cards, as emulators set it. */
    static const struct vc_memory_types hole = {
        0xC06, 1, { { 0xC0000000ul, 0, 0xC0000800ul, 0xF } }
    };
    struct vc_memory_types types;

    CHECK(!vc_is_card_memory(0xD2251000ul, &dell)); /* Windows' memory there */
    CHECK(!vc_is_card_memory(0xDCFFF000ul, &dell));
    CHECK(vc_is_card_memory(0xDD000000ul, &dell)); /* taken for graphics */
    CHECK(vc_is_card_memory(0xE0000000ul, &dell)); /* the screen */
    CHECK(vc_is_card_memory(0xFEE00000ul, &dell));
    CHECK(!vc_is_card_memory(0x00100000ul, &dell));
    CHECK(!vc_is_card_memory(0x80000000ul, &hole));
    CHECK(vc_is_card_memory(0xFD000000ul, &hole));

    types = hole;
    types.range[0][0] |= 1; /* write-combining */
    CHECK(vc_is_card_memory(0xFD000000ul, &types));
    types.range[0][2] &= ~0x800ul; /* switched off: the rest applies */
    CHECK(!vc_is_card_memory(0xFD000000ul, &types));
    types.standard = 0x006; /* MTRRs off: only the address is left */
    CHECK(vc_is_card_memory(0xFD000000ul, &types));
    CHECK(!vc_is_card_memory(0x7FFFF000ul, &types));
}

int main(void)
{
    test_card_memory();
    test_order();
    test_turns();
    test_needs();
    test_limits();
    test_ranges();
    printf("rules: %d checks, %d failed\n", checks, failures);
    return failures != 0;
}
