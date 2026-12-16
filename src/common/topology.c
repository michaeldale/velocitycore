#include "velocitycore/topology.h"

#define MP_POINTER_BYTES 16ul
#define MP_HEADER_BYTES 44ul
#define MP_PROCESSOR_BYTES 20ul
#define MP_OTHER_BYTES 8ul
#define RSDP_BYTES 20ul
#define MADT_HEADER_BYTES 44ul
#define MAX_TABLE_BYTES 0x10000ul

static vc_u32 read16(const vc_u8 *p)
{
    return (vc_u32)p[0] | ((vc_u32)p[1] << 8);
}

static vc_u32 read32(const vc_u8 *p)
{
    return read16(p) | (read16(p + 2) << 16);
}

static int same(const vc_u8 *p, const char *text, vc_u32 bytes)
{
    vc_u32 i;

    for (i = 0; i < bytes; i++) {
        if (p[i] != (vc_u8)text[i]) {
            return 0;
        }
    }
    return 1;
}

static int sums_to_zero(const vc_u8 *p, vc_u32 bytes)
{
    vc_u32 sum = 0;

    while (bytes--) {
        sum += *p++;
    }
    return (sum & 0xFFul) == 0;
}

/* Both structures sit on a 16-byte boundary. */
static vc_u32 find_structure(const vc_u8 *memory, vc_u32 bytes,
                             const char *signature, vc_u32 signature_bytes,
                             vc_u32 structure_bytes)
{
    vc_u32 at;

    for (at = 0; at + structure_bytes <= bytes; at += 16) {
        if (same(memory + at, signature, signature_bytes) &&
            sums_to_zero(memory + at, structure_bytes)) {
            return at;
        }
    }
    return VC_NOT_FOUND;
}

vc_u32 vc_find_mp_pointer(const vc_u8 *memory, vc_u32 bytes)
{
    return find_structure(memory, bytes, "_MP_", 4, MP_POINTER_BYTES);
}

vc_u32 vc_find_rsdp(const vc_u8 *memory, vc_u32 bytes)
{
    return find_structure(memory, bytes, "RSD PTR ", 8, RSDP_BYTES);
}

vc_u32 vc_mp_table_address(const vc_u8 *mp_pointer)
{
    return read32(mp_pointer + 4);
}

vc_u32 vc_rsdt_address(const vc_u8 *rsdp)
{
    return read32(rsdp + 16);
}

vc_u32 vc_mp_table_length(const vc_u8 *table)
{
    return same(table, "PCMP", 4) ? read16(table + 4) : 0;
}

vc_u32 vc_acpi_table_length(const vc_u8 *table, const char *signature)
{
    return same(table, signature, 4) ? read32(table + 4) : 0;
}

static void clear_list(struct vc_cpu_list *list)
{
    vc_u32 i;

    list->count = 0;
    list->dropped = 0;
    list->apic_address = 0;
    for (i = 0; i < VC_MAX_CPUS; i++) {
        list->apic_id[i] = 0;
        list->flags[i] = 0;
    }
}

static void add_cpu(struct vc_cpu_list *list, vc_u32 apic_id, vc_u32 flags)
{
    /* 255 is the broadcast ID, so it is never one processor. */
    if (list->count >= VC_MAX_CPUS || apic_id > 254) {
        list->dropped++;
        return;
    }
    list->apic_id[list->count] = (vc_u8)apic_id;
    list->flags[list->count] = (vc_u8)flags;
    list->count++;
}

int vc_read_mp_table(const vc_u8 *table, vc_u32 bytes, struct vc_cpu_list *list)
{
    vc_u32 length;
    vc_u32 entries;
    vc_u32 at = MP_HEADER_BYTES;

    clear_list(list);
    if (bytes < MP_HEADER_BYTES) {
        return 0;
    }
    length = vc_mp_table_length(table);
    if (length < MP_HEADER_BYTES || length > bytes ||
        !sums_to_zero(table, length)) {
        return 0;
    }
    list->apic_address = read32(table + 36);

    for (entries = read16(table + 34); entries != 0; entries--) {
        /* Type 0 is a processor and is longer than every other type. */
        vc_u32 size = MP_OTHER_BYTES;

        if (at >= length) {
            return 0;
        }
        if (table[at] == 0) {
            size = MP_PROCESSOR_BYTES;
        }
        if (at + size > length) {
            return 0;
        }
        if (table[at] == 0) {
            add_cpu(list, table[at + 1], table[at + 3] & 3u);
        }
        at += size;
    }
    return list->count != 0;
}

int vc_read_madt(const vc_u8 *table, vc_u32 bytes, struct vc_cpu_list *list)
{
    vc_u32 length;
    vc_u32 at = MADT_HEADER_BYTES;

    clear_list(list);
    if (bytes < MADT_HEADER_BYTES) {
        return 0;
    }
    length = vc_acpi_table_length(table, "APIC");
    if (length < MADT_HEADER_BYTES || length > bytes ||
        length > MAX_TABLE_BYTES || !sums_to_zero(table, length)) {
        return 0;
    }
    list->apic_address = read32(table + 36);

    while (at + 2 <= length) {
        vc_u32 size = table[at + 1];

        /* A short entry would loop for ever or read past the end. */
        if (size < 2 || at + size > length) {
            return 0;
        }
        if (table[at] == 0 && size >= 8) {
            /* Type 0: local APIC. Its one flag we use is "enabled". */
            add_cpu(list, table[at + 3], read32(table + at + 4) & 1u);
        } else if (table[at] == 9 && size >= 16 &&
                   (read32(table + at + 8) & 1u) != 0) {
            /* Type 9: x2APIC entry, for IDs of 255 and above. Counted only. */
            list->dropped++;
        }
        at += size;
    }
    return list->count != 0;
}

static vc_u32 bits_for(vc_u32 count)
{
    vc_u32 bits = 0;

    while (bits < 8 && (1ul << bits) < count) {
        bits++;
    }
    return bits;
}

vc_u32 vc_thread_bits(const struct vc_cpuid *cpuid)
{
    vc_u32 logical;
    vc_u32 cores;
    int intel = cpuid->vendor[0] == 0x756E6547ul &&  /* Genu */
                cpuid->vendor[1] == 0x49656E69ul &&  /* ineI */
                cpuid->vendor[2] == 0x6C65746Eul;    /* ntel */

    /* Leaf 0Bh says it directly: level 0 is the thread level. */
    if (cpuid->max_leaf >= 0x0Bul && (cpuid->leaf0b[1] & 0xFFFFul) != 0 &&
        ((cpuid->leaf0b[2] >> 8) & 0xFFul) == 1) {
        return cpuid->leaf0b[0] & 31ul;
    }
    /* Leaf 1 EDX bit 28: more than one logical processor in the package. */
    if ((cpuid->leaf1[3] & 0x10000000ul) == 0) {
        return 0;
    }
    logical = (cpuid->leaf1[1] >> 16) & 0xFFul;

    if (!intel) {
        /*
         * AMD sets bit 28 for plain multi-core chips. Threads per core come
         * from leaf 8000001Eh, which older chips without SMT do not have.
         * Family 15h reports the two halves of a module here; they are
         * separate integer cores, so they are not treated as hyperthreads.
         */
        vc_u32 family = (cpuid->leaf1[0] >> 8) & 15ul;

        if (family == 15) {
            family += (cpuid->leaf1[0] >> 20) & 0xFFul;
        }
        if (cpuid->amd_max_leaf >= 0x8000001Eul && family >= 0x17) {
            return bits_for(((cpuid->amd_leaf1e_ebx >> 8) & 0xFFul) + 1);
        }
        return 0;
    }
    if (cpuid->max_leaf >= 4) {
        cores = (cpuid->leaf4_eax >> 26) + 1;
        return bits_for(logical / cores);
    }
    /*
     * No leaf 4. On a Pentium 4 every extra logical processor is a
     * hyperthread. On Nehalem and later the BIOS option "CPUID Limit" hides
     * the leaf; those chips keep one thread bit even with hyperthreading off
     * (from Glidulator's technical reference, section 5; not checked by us).
     */
    {
        vc_u32 family = (cpuid->leaf1[0] >> 8) & 15ul;
        vc_u32 model = ((cpuid->leaf1[0] >> 4) & 15ul) |
                       ((cpuid->leaf1[0] >> 12) & 0xF0ul);

        if (family == 15) {
            return bits_for(logical);
        }
        if (family == 6 && model >= 0x1A && model != 0x1D) {
            return 1;
        }
    }
    return 0;
}
