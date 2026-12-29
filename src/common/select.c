#include "velocitycore/select.h"

#define CHUNK 4096ul
#define OVERLAP 32ul /* a structure may start just before the end of a chunk */

/* Static because a VxD has a small stack. Callers never run at the same time. */
static vc_u8 table[CHUNK * 2];
static vc_u8 entry[CHUNK];

static vc_u32 enabled_count(const struct vc_cpu_list *list)
{
    vc_u32 i;
    vc_u32 count = 0;

    for (i = 0; i < list->count; i++) {
        if (list->flags[i] & VC_CPU_ENABLED) {
            count++;
        }
    }
    return count;
}

int vc_lists_processor(const struct vc_cpu_list *list, vc_u32 apic_id)
{
    vc_u32 i;

    for (i = 0; i < list->count; i++) {
        if ((list->flags[i] & VC_CPU_ENABLED) && list->apic_id[i] == apic_id) {
            return 1;
        }
    }
    return 0;
}

vc_u32 vc_own_apic_id(const struct vc_cpu_list *list, vc_u32 from_apic, vc_u32 from_cpuid)
{
    return !vc_lists_processor(list, from_apic) && vc_lists_processor(list, from_cpuid)
               ? from_cpuid : from_apic;
}

typedef vc_u32 (*find_fn)(const vc_u8 *memory, vc_u32 bytes);

/* Looks for a structure between two physical addresses. */
static vc_u32 scan(vc_read_fn read, vc_u32 from, vc_u32 to, find_fn find)
{
    while (from < to) {
        vc_u32 bytes = to - from;
        vc_u32 at;

        if (bytes > CHUNK) {
            bytes = CHUNK;
        }
        if (!read(from, entry, bytes)) {
            return 0;
        }
        at = find(entry, bytes);
        if (at != VC_NOT_FOUND) {
            return from + at;
        }
        if (bytes < CHUNK) {
            break;
        }
        from += CHUNK - OVERLAP;
    }
    return 0;
}

static vc_u32 scan_bios(vc_read_fn read, find_fn find)
{
    vc_u8 word[2];
    vc_u32 ebda = 0;
    vc_u32 at = 0;

    if (read(0x40Eul, word, 2)) {
        ebda = ((vc_u32)word[0] | ((vc_u32)word[1] << 8)) << 4;
    }
    /* DOS may have moved the EBDA, so the usual places are read as well. */
    if (ebda >= 0x70000ul && ebda <= 0x9FC00ul) {
        at = scan(read, ebda, ebda + 0x400ul, find);
    }
    if (!at) {
        at = scan(read, 0x9FC00ul, 0xA0000ul, find);
    }
    if (!at) {
        at = scan(read, 0xE0000ul, 0x100000ul, find);
    }
    return at;
}

/* Reads a whole table into `out`. Zero if it is too big or unreadable. */
static vc_u32 read_table(vc_read_fn read, vc_u32 address, vc_u32 length,
                         vc_u8 *out, vc_u32 room)
{
    vc_u32 at;

    if (length == 0 || length > room) {
        return 0;
    }
    for (at = 0; at < length; at += CHUNK) {
        vc_u32 bytes = length - at > CHUNK ? CHUNK : length - at;

        if (!read(address + at, out + at, bytes)) {
            return 0;
        }
    }
    return length;
}

static int find_mp(vc_read_fn read, struct vc_cpu_list *list)
{
    vc_u8 head[16];
    vc_u32 at = scan_bios(read, vc_find_mp_pointer);
    vc_u32 address;
    vc_u32 length;

    if (!at || !read(at, head, sizeof head)) {
        return 0;
    }
    address = vc_mp_table_address(head);
    if (!address || !read(address, head, sizeof head)) {
        return 0;
    }
    length = read_table(read, address, vc_mp_table_length(head), table,
                        sizeof table);
    return length != 0 && vc_read_mp_table(table, length, list);
}

static int find_acpi(vc_read_fn read, struct vc_cpu_list *list)
{
    vc_u8 head[20];
    vc_u32 at = scan_bios(read, vc_find_rsdp);
    vc_u32 address;
    vc_u32 length;
    vc_u32 i;

    if (!at || !read(at, head, sizeof head)) {
        return 0;
    }
    address = vc_rsdt_address(head);
    if (!address || !read(address, head, sizeof head)) {
        return 0;
    }
    length = read_table(read, address, vc_acpi_table_length(head, "RSDT"), entry,
                        sizeof entry);
    for (i = 36; i + 4 <= length; i += 4) {
        vc_u32 bytes;

        address = (vc_u32)entry[i] | ((vc_u32)entry[i + 1] << 8) |
                  ((vc_u32)entry[i + 2] << 16) | ((vc_u32)entry[i + 3] << 24);
        if (!address || !read(address, head, sizeof head)) {
            continue;
        }
        bytes = vc_acpi_table_length(head, "APIC");
        if (bytes && read_table(read, address, bytes, table, sizeof table)) {
            return vc_read_madt(table, bytes, list);
        }
    }
    return 0;
}

vc_u32 vc_find_processors(vc_read_fn read, struct vc_cpu_list *list)
{
    static struct vc_cpu_list mp;
    int have_acpi = find_acpi(read, list);
    int have_mp = find_mp(read, &mp);

    if (have_mp && (!have_acpi || enabled_count(&mp) > enabled_count(list))) {
        *list = mp;
        return VC_SOURCE_MP;
    }
    if (have_acpi) {
        return VC_SOURCE_ACPI;
    }
    list->count = 0;
    list->dropped = 0;
    list->apic_address = 0;
    return VC_SOURCE_NONE;
}

static void add(struct vc_choice *choice, vc_u32 apic_id, vc_u32 kind, vc_u32 limit)
{
    if (choice->count < limit) {
        choice->apic_id[choice->count] = (vc_u8)apic_id;
        choice->kind[choice->count] = (vc_u8)kind;
        choice->count++;
    }
}

static int core_taken(const struct vc_choice *choice, vc_u32 core, vc_u32 bits)
{
    vc_u32 i;

    for (i = 0; i < choice->count; i++) {
        if (((vc_u32)choice->apic_id[i] >> bits) == core) {
            return 1;
        }
    }
    return 0;
}

static int id_taken(const struct vc_choice *choice, vc_u32 apic_id)
{
    return core_taken(choice, apic_id, 0);
}

void vc_choose_workers(const struct vc_cpu_list *list, vc_u32 source,
                       const struct vc_cpuid *cpuid, vc_u32 boot_apic_id,
                       vc_u32 policy, vc_u32 limit, struct vc_choice *choice)
{
    static struct vc_cpu_list probe;
    vc_u32 bits = vc_thread_bits(cpuid);
    vc_u32 boot_core = boot_apic_id >> bits;
    vc_u32 logical = (cpuid->leaf1[1] >> 16) & 0xFFul;
    vc_u32 pass;
    vc_u32 i;

    if (limit > VC_MAX_WORKERS) {
        limit = VC_MAX_WORKERS;
    }
    choice->source = source;
    choice->count = 0;
    choice->left_out = 0;

    if (enabled_count(list) <= 1 && (cpuid->leaf1[3] & 0x10000000ul) != 0 &&
        logical > 1) {
        vc_u32 base = boot_apic_id;
        vc_u32 span = 1;

        /* IDs in one package share the bits above the processor count. */
        while (span < logical && span < VC_MAX_CPUS) {
            span <<= 1;
        }
        base &= ~(span - 1);
        probe.count = 0;
        for (i = 0; i < span && base + i < 255; i++) {
            probe.apic_id[probe.count] = (vc_u8)(base + i);
            probe.flags[probe.count] = VC_CPU_ENABLED;
            probe.count++;
        }
        list = &probe;
        choice->source = VC_SOURCE_PROBE;
    }

    /* Pass 0: one per free core. 1: their siblings. 2: core 0's siblings. */
    for (pass = 0; pass < 3; pass++) {
        for (i = 0; i < list->count; i++) {
            vc_u32 id = list->apic_id[i];
            vc_u32 core = id >> bits;

            if (!(list->flags[i] & VC_CPU_ENABLED) || id == boot_apic_id ||
                id_taken(choice, id)) {
                continue;
            }
            if (pass == 0) {
                if (core != boot_core && !core_taken(choice, core, bits)) {
                    add(choice, id, VC_KIND_CORE, limit);
                }
            } else if ((core == boot_core) == (pass == 2)) {
                if (policy == VC_POLICY_ALL_THREADS) {
                    add(choice, id, pass == 2 ? VC_KIND_BOOT_THREAD : VC_KIND_THREAD,
                        limit);
                } else {
                    choice->left_out++;
                }
            }
        }
    }
}
