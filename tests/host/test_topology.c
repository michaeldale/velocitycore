/* Host tests for src/common/topology.c. */
#include <stdio.h>
#include <string.h>

#include "velocitycore/topology.h"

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

static void test_finders(void)
{
    static vc_u8 memory[1024];

    memset(memory, 0, sizeof memory);
    CHECK(vc_find_mp_pointer(memory, sizeof memory) == VC_NOT_FOUND);
    memcpy(memory + 256, "_MP_", 4);
    memory[256 + 4] = 0x78;
    memory[256 + 5] = 0x56;
    memory[256 + 8] = 1;
    CHECK(vc_find_mp_pointer(memory, sizeof memory) == VC_NOT_FOUND); /* bad sum */
    fix_sum(memory + 256, 16, 10);
    CHECK(vc_find_mp_pointer(memory, sizeof memory) == 256);
    CHECK(vc_mp_table_address(memory + 256) == 0x5678ul);
    CHECK(vc_find_mp_pointer(memory, 260) == VC_NOT_FOUND); /* cut short */

    memcpy(memory + 512, "RSD PTR ", 8);
    memory[512 + 19] = 0x0F;
    fix_sum(memory + 512, 20, 8);
    CHECK(vc_find_rsdp(memory, sizeof memory) == 512);
    CHECK(vc_rsdt_address(memory + 512) == 0x0F000000ul);
}

static vc_u32 make_mp(vc_u8 *t, int processors)
{
    vc_u32 at = 44;
    int i;

    memset(t, 0, 512);
    memcpy(t, "PCMP", 4);
    t[34] = (vc_u8)(processors + 1);
    t[38] = 0xE0;
    t[39] = 0xFE;
    for (i = 0; i < processors; i++) {
        t[at + 1] = (vc_u8)(i * 2);
        t[at + 3] = (vc_u8)(i == 0 ? 3 : 1);
        at += 20;
    }
    t[at] = 1; /* one bus entry */
    at += 8;
    t[4] = (vc_u8)at;
    fix_sum(t, at, 7);
    return at;
}

static void test_mp_table(void)
{
    static vc_u8 t[512];
    struct vc_cpu_list list;
    vc_u32 bytes = make_mp(t, 4);

    CHECK(vc_mp_table_length(t) == bytes);
    CHECK(vc_read_mp_table(t, bytes, &list));
    CHECK(list.count == 4 && list.dropped == 0);
    CHECK(list.apic_address == 0xFEE00000ul);
    CHECK(list.apic_id[3] == 6);
    CHECK(list.flags[0] == (VC_CPU_ENABLED | VC_CPU_BOOT));
    CHECK(list.flags[1] == VC_CPU_ENABLED);
    CHECK(!vc_read_mp_table(t, bytes - 1, &list)); /* mapped too little */
    t[60]++;
    CHECK(!vc_read_mp_table(t, bytes, &list)); /* bad sum */
    bytes = make_mp(t, 4);
    t[34] = 60; /* more entries than fit */
    fix_sum(t, bytes, 7);
    CHECK(!vc_read_mp_table(t, bytes, &list));
}

static void test_madt(void)
{
    static vc_u8 t[256];
    struct vc_cpu_list list;
    vc_u32 at = 44;
    vc_u32 i;

    memset(t, 0, sizeof t);
    memcpy(t, "APIC", 4);
    t[39] = 0xFE;
    t[38] = 0xE0;
    for (i = 0; i < 3; i++) {
        t[at + 1] = 8;
        t[at + 3] = (vc_u8)i;
        t[at + 4] = (vc_u8)(i != 2); /* the third is disabled */
        at += 8;
    }
    t[at] = 1; /* I/O APIC entry, skipped */
    t[at + 1] = 12;
    at += 12;
    t[at] = 9; /* x2APIC entry, counted as dropped */
    t[at + 1] = 16;
    t[at + 8] = 1;
    at += 16;
    t[4] = (vc_u8)at;
    fix_sum(t, at, 9);
    CHECK(vc_read_madt(t, at, &list));
    CHECK(list.count == 3 && list.dropped == 1);
    CHECK(list.flags[1] == VC_CPU_ENABLED && list.flags[2] == 0);
    CHECK(list.apic_address == 0xFEE00000ul);

    t[45] = 0; /* a zero-length entry must not loop for ever */
    fix_sum(t, at, 9);
    CHECK(!vc_read_madt(t, at, &list));
    CHECK(vc_acpi_table_length(t, "RSDT") == 0);
}

/* The MADT of QEMU 11.1, -machine pc -smp 4,sockets=1,cores=2,threads=2, read
 * from its memory on 2026-12-17. */
static void test_qemu_madt(void)
{
    static const vc_u8 t[144] = {
        0x41, 0x50, 0x49, 0x43, 0x90, 0x00, 0x00, 0x00, 0x03, 0x49, 0x42, 0x4F,
        0x43, 0x48, 0x53, 0x20, 0x42, 0x58, 0x50, 0x43, 0x20, 0x20, 0x20, 0x20,
        0x01, 0x00, 0x00, 0x00, 0x42, 0x58, 0x50, 0x43, 0x01, 0x00, 0x00, 0x00,
        0x00, 0x00, 0xE0, 0xFE, 0x01, 0x00, 0x00, 0x00, 0x00, 0x08, 0x00, 0x00,
        0x01, 0x00, 0x00, 0x00, 0x00, 0x08, 0x01, 0x01, 0x01, 0x00, 0x00, 0x00,
        0x00, 0x08, 0x02, 0x02, 0x01, 0x00, 0x00, 0x00, 0x00, 0x08, 0x03, 0x03,
        0x01, 0x00, 0x00, 0x00, 0x01, 0x0C, 0x00, 0x00, 0x00, 0x00, 0xC0, 0xFE,
        0x00, 0x00, 0x00, 0x00, 0x02, 0x0A, 0x00, 0x00, 0x02, 0x00, 0x00, 0x00,
        0x00, 0x00, 0x02, 0x0A, 0x00, 0x05, 0x05, 0x00, 0x00, 0x00, 0x0D, 0x00,
        0x02, 0x0A, 0x00, 0x09, 0x09, 0x00, 0x00, 0x00, 0x0D, 0x00, 0x02, 0x0A,
        0x00, 0x0A, 0x0A, 0x00, 0x00, 0x00, 0x0D, 0x00, 0x02, 0x0A, 0x00, 0x0B,
        0x0B, 0x00, 0x00, 0x00, 0x0D, 0x00, 0x04, 0x06, 0xFF, 0x00, 0x00, 0x01
    };
    struct vc_cpu_list list;

    CHECK(vc_read_madt(t, sizeof t, &list));
    CHECK(list.count == 4 && list.dropped == 0);
    CHECK(list.apic_id[0] == 0 && list.apic_id[3] == 3);
    CHECK(list.flags[3] == VC_CPU_ENABLED);
    CHECK(list.apic_address == 0xFEE00000ul);
}

static void intel(struct vc_cpuid *c, vc_u32 signature, vc_u32 logical)
{
    memset(c, 0, sizeof *c);
    c->vendor[0] = 0x756E6547ul;
    c->vendor[1] = 0x49656E69ul;
    c->vendor[2] = 0x6C65746Eul;
    c->leaf1[0] = signature;
    c->leaf1[1] = logical << 16;
    c->leaf1[3] = logical > 1 ? 0x10000000ul : 0;
}

static void test_thread_bits(void)
{
    struct vc_cpuid c;

    intel(&c, 0x106C2ul, 2); /* Atom N280: one core, two threads */
    c.max_leaf = 10;
    c.leaf4_eax = 0;
    CHECK(vc_thread_bits(&c) == 1);

    intel(&c, 0x1067Aul, 2); /* Core 2 Duo: two cores, no threads */
    c.max_leaf = 13;
    c.leaf4_eax = 1ul << 26;
    CHECK(vc_thread_bits(&c) == 0);

    intel(&c, 0x306C3ul, 16); /* Haswell, leaf 0Bh */
    c.max_leaf = 13;
    c.leaf0b[0] = 1;
    c.leaf0b[1] = 2;
    c.leaf0b[2] = 0x100;
    CHECK(vc_thread_bits(&c) == 1);

    intel(&c, 0x306C3ul, 16); /* the same with "CPUID Limit" on */
    c.max_leaf = 3;
    CHECK(vc_thread_bits(&c) == 1);

    intel(&c, 0xF29ul, 2); /* Pentium 4 with hyperthreading */
    c.max_leaf = 2;
    CHECK(vc_thread_bits(&c) == 1);

    intel(&c, 0x683ul, 1); /* Pentium III */
    c.max_leaf = 2;
    CHECK(vc_thread_bits(&c) == 0);

    memset(&c, 0, sizeof c); /* AMD FX-6300: modules are not hyperthreads */
    c.max_leaf = 13;
    c.leaf1[0] = 0x600F20ul;
    c.leaf1[1] = 6ul << 16;
    c.leaf1[3] = 0x10000000ul;
    c.amd_max_leaf = 0x8000001Eul;
    c.amd_leaf1e_ebx = 0x100;
    CHECK(vc_thread_bits(&c) == 0);

    c.leaf1[0] = 0xA50F00ul; /* Ryzen, family 19h */
    c.leaf1[1] = 16ul << 16;
    CHECK(vc_thread_bits(&c) == 1);
}

int main(void)
{
    test_finders();
    test_mp_table();
    test_madt();
    test_qemu_madt();
    test_thread_bits();
    printf("topology: %d checks, %d failed\n", checks, failures);
    return failures != 0;
}
