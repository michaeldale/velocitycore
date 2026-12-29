/* Host tests for src/common/select.c. */
#include <stdio.h>
#include <string.h>

#include "velocitycore/select.h"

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

/* Physical memory: the first megabyte, and one page at 7FE2000h. */
static vc_u8 low[0x100000];
static vc_u8 high[0x2000];
static int reads_too_big;

static int read_memory(vc_u32 address, void *out, vc_u32 bytes)
{
    if (bytes > 4096) {
        reads_too_big++;
        return 0;
    }
    if (address + bytes <= sizeof low) {
        memcpy(out, low + address, bytes);
        return 1;
    }
    if (address >= 0x7FE2000ul && address + bytes <= 0x7FE2000ul + sizeof high) {
        memcpy(out, high + (address - 0x7FE2000ul), bytes);
        return 1;
    }
    return 0;
}

static void fix_sum(vc_u8 *p, vc_u32 bytes, vc_u32 at)
{
    vc_u32 i;
    vc_u32 sum = 0;

    p[at] = 0;
    for (i = 0; i < bytes; i++) {
        sum += p[i];
    }
    p[at] = (vc_u8)(0x100 - (sum & 0xFF));
}

static void put32(vc_u8 *p, vc_u32 value)
{
    p[0] = (vc_u8)value;
    p[1] = (vc_u8)(value >> 8);
    p[2] = (vc_u8)(value >> 16);
    p[3] = (vc_u8)(value >> 24);
}

static void put_mp(vc_u32 pointer_at, int processors)
{
    vc_u8 *p = low + pointer_at;
    vc_u8 *t = low + 0xF6000ul;
    vc_u32 at = 44;
    int i;

    memset(t, 0, 512);
    memcpy(p, "_MP_", 4);
    put32(p + 4, 0xF6000ul);
    p[8] = 1;
    fix_sum(p, 16, 10);
    memcpy(t, "PCMP", 4);
    t[34] = (vc_u8)processors;
    put32(t + 36, 0xFEE00000ul);
    for (i = 0; i < processors; i++) {
        t[at + 1] = (vc_u8)i;
        t[at + 3] = (vc_u8)(i == 0 ? 3 : 1);
        at += 20;
    }
    t[4] = (vc_u8)at;
    fix_sum(t, at, 7);
}

static void put_acpi(vc_u32 pointer_at, int processors)
{
    vc_u8 *p = low + pointer_at;
    vc_u8 *r = high;
    vc_u8 *m = high + 0x100;
    vc_u32 at = 44;
    int i;

    memcpy(p, "RSD PTR ", 8);
    put32(p + 16, 0x7FE2000ul);
    fix_sum(p, 20, 8);
    memcpy(r, "RSDT", 4);
    put32(r + 4, 44);
    put32(r + 36, 0x1234ul << 16); /* a table that cannot be read */
    put32(r + 40, 0x7FE2100ul);
    memcpy(m, "APIC", 4);
    put32(m + 36, 0xFEE00000ul);
    for (i = 0; i < processors; i++) {
        m[at + 1] = 8;
        m[at + 3] = (vc_u8)i;
        m[at + 4] = 1;
        at += 8;
    }
    put32(m + 4, at);
    fix_sum(m, at, 9);
}

static void test_find(void)
{
    struct vc_cpu_list list;

    memset(low, 0, sizeof low);
    CHECK(vc_find_processors(read_memory, &list) == VC_SOURCE_NONE);
    CHECK(list.count == 0);

    put_mp(0xF5480ul, 4); /* QEMU with four sockets and no ACPI */
    CHECK(vc_find_processors(read_memory, &list) == VC_SOURCE_MP);
    CHECK(list.count == 4 && list.apic_id[3] == 3);

    put_mp(0xF5480ul, 1); /* QEMU, one package: only ACPI lists them all */
    put_acpi(0xF52E0ul, 4);
    CHECK(vc_find_processors(read_memory, &list) == VC_SOURCE_ACPI);
    CHECK(list.count == 4);

    put_mp(0xF5480ul, 4); /* the fuller table wins */
    put_acpi(0xF52E0ul, 1);
    CHECK(vc_find_processors(read_memory, &list) == VC_SOURCE_MP);
    CHECK(list.count == 4);

    /* A pointer in the last KB of base memory, with a moved EBDA. */
    memset(low, 0, sizeof low);
    low[0x40E] = 0x0B;
    low[0x40F] = 0x02;
    put_acpi(0x9FC20ul, 2);
    CHECK(vc_find_processors(read_memory, &list) == VC_SOURCE_ACPI);
    CHECK(list.count == 2);

    /* A pointer across the end of a 4 KB read. */
    memset(low, 0, sizeof low);
    put_acpi(0xE0FF0ul, 2);
    CHECK(vc_find_processors(read_memory, &list) == VC_SOURCE_ACPI);
    put_acpi(0xFFFE0ul, 2);
    CHECK(vc_find_processors(read_memory, &list) == VC_SOURCE_ACPI);
    CHECK(reads_too_big == 0);
}

static void intel(struct vc_cpuid *c, vc_u32 logical, vc_u32 thread_bits)
{
    memset(c, 0, sizeof *c);
    c->vendor[0] = 0x756E6547ul;
    c->vendor[1] = 0x49656E69ul;
    c->vendor[2] = 0x6C65746Eul;
    c->max_leaf = 11;
    c->leaf1[1] = logical << 16;
    c->leaf1[3] = logical > 1 ? 0x10000000ul : 0;
    c->leaf0b[0] = thread_bits;
    c->leaf0b[1] = 1ul << thread_bits;
    c->leaf0b[2] = 0x100;
}

static void fill(struct vc_cpu_list *list, int count)
{
    int i;

    memset(list, 0, sizeof *list);
    for (i = 0; i < count; i++) {
        list->apic_id[i] = (vc_u8)i;
        list->flags[i] = VC_CPU_ENABLED;
    }
    list->count = (vc_u32)count;
}

static void test_choose(void)
{
    struct vc_cpu_list list;
    struct vc_cpuid c;
    struct vc_choice w;

    intel(&c, 1, 0); /* one processor */
    fill(&list, 1);
    vc_choose_workers(&list, VC_SOURCE_ACPI, &c, 0, VC_POLICY_CORES, 16, &w);
    CHECK(w.count == 0 && w.left_out == 0);

    intel(&c, 4, 0); /* four cores, one of them disabled by the BIOS */
    fill(&list, 4);
    list.flags[2] = 0;
    vc_choose_workers(&list, VC_SOURCE_ACPI, &c, 0, VC_POLICY_CORES, 16, &w);
    CHECK(w.count == 2 && w.apic_id[0] == 1 && w.apic_id[1] == 3);
    CHECK(w.kind[0] == VC_KIND_CORE && w.source == VC_SOURCE_ACPI);

    intel(&c, 8, 1); /* four cores, eight threads */
    fill(&list, 8);
    vc_choose_workers(&list, VC_SOURCE_ACPI, &c, 0, VC_POLICY_CORES, 16, &w);
    CHECK(w.count == 3 && w.apic_id[0] == 2 && w.apic_id[2] == 6);
    CHECK(w.left_out == 4);
    vc_choose_workers(&list, VC_SOURCE_ACPI, &c, 0, VC_POLICY_ALL_THREADS, 16, &w);
    CHECK(w.count == 7 && w.left_out == 0);
    CHECK(w.apic_id[2] == 6 && w.kind[2] == VC_KIND_CORE);
    CHECK(w.apic_id[3] == 3 && w.kind[3] == VC_KIND_THREAD);
    CHECK(w.apic_id[6] == 1 && w.kind[6] == VC_KIND_BOOT_THREAD);
    vc_choose_workers(&list, VC_SOURCE_ACPI, &c, 0, VC_POLICY_ALL_THREADS, 2, &w);
    CHECK(w.count == 2);

    intel(&c, 2, 1); /* Atom: only core 0's own thread is left */
    fill(&list, 2);
    vc_choose_workers(&list, VC_SOURCE_ACPI, &c, 0, VC_POLICY_CORES, 16, &w);
    CHECK(w.count == 0 && w.left_out == 1);
    vc_choose_workers(&list, VC_SOURCE_ACPI, &c, 0, VC_POLICY_ALL_THREADS, 16, &w);
    CHECK(w.count == 1 && w.kind[0] == VC_KIND_BOOT_THREAD);

    intel(&c, 4, 0); /* QEMU, one package, no ACPI: the table hides three */
    fill(&list, 1);
    vc_choose_workers(&list, VC_SOURCE_MP, &c, 0, VC_POLICY_CORES, 16, &w);
    CHECK(w.count == 3 && w.source == VC_SOURCE_PROBE && w.apic_id[2] == 3);

    intel(&c, 6, 0); /* six in a package: IDs may have gaps, so eight are tried */
    vc_choose_workers(&list, VC_SOURCE_MP, &c, 0, VC_POLICY_CORES, 16, &w);
    CHECK(w.count == 7);

    fill(&list, 0); /* no table at all, and core 0 is not ID 0 */
    intel(&c, 2, 0);
    vc_choose_workers(&list, VC_SOURCE_NONE, &c, 5, VC_POLICY_CORES, 16, &w);
    CHECK(w.count == 1 && w.apic_id[0] == 4);
}

/* HP t630, AMD GX-420GI: CPUID says 0, the APIC and both tables say 16
 * (docs/issues/2026-12-29-core-0-taken-for-a-worker-on-amd.md). */
static void test_own_id(void)
{
    struct vc_cpu_list list;
    struct vc_cpuid c;
    struct vc_choice w;
    int i;

    memset(&c, 0, sizeof c);
    c.vendor[0] = 0x68747541ul;
    c.vendor[1] = 0x69746E65ul;
    c.vendor[2] = 0x444D4163ul;
    c.max_leaf = 13;
    c.leaf1[0] = 0x00660F01ul;
    c.leaf1[1] = 0x00040800ul;
    c.leaf1[2] = 0x76D8320Bul;
    c.leaf1[3] = 0x178BFBFFul;
    c.amd_max_leaf = 0x8000001Eul;
    c.amd_leaf1e_ebx = 0x100;
    fill(&list, 4);
    for (i = 0; i < 4; i++) {
        list.apic_id[i] = (vc_u8)(16 + i);
    }
    CHECK(vc_own_apic_id(&list, 16, c.leaf1[1] >> 24) == 16);
    vc_choose_workers(&list, VC_SOURCE_ACPI, &c, vc_own_apic_id(&list, 16, 0), VC_POLICY_CORES,
                      16, &w);
    CHECK(w.count == 3 && w.apic_id[0] == 17 && w.apic_id[1] == 18 && w.apic_id[2] == 19);
    CHECK(w.left_out == 0);

    /* With CPUID's, core 0 itself is chosen, so the driver must notice first. */
    vc_choose_workers(&list, VC_SOURCE_ACPI, &c, 0, VC_POLICY_CORES, 16, &w);
    CHECK(w.count == 4 && w.apic_id[0] == 16);
    CHECK(!vc_lists_processor(&list, 0) && vc_lists_processor(&list, 16));
    list.flags[0] = 0;
    CHECK(!vc_lists_processor(&list, 16));

    fill(&list, 4);
    CHECK(vc_own_apic_id(&list, 0, 0) == 0);
    CHECK(vc_own_apic_id(&list, 2, 0) == 2);  /* both listed: the APIC's */
    CHECK(vc_own_apic_id(&list, 9, 1) == 1);  /* only CPUID's is listed */
    CHECK(vc_own_apic_id(&list, 9, 8) == 9);  /* neither: the driver refuses */
    CHECK(!vc_lists_processor(&list, 9));
}

int main(void)
{
    test_find();
    test_choose();
    test_own_id();
    printf("select: %d checks, %d failed\n", checks, failures);
    return failures != 0;
}
