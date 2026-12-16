/*
 * VCSURVEY.EXE: reports what a Windows 9x machine offers VelocityCore.
 * Read-only. Needs VCSURVEY.VXD beside it. Writes VCSURVEY.TXT there too.
 */
#include <windows.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "velocitycore/build.h"
#include "velocitycore/phase0.h"
#include "velocitycore/topology.h"

static FILE *report;
static HANDLE vxd;

static void say(const char *format, ...)
{
    va_list arguments;

    va_start(arguments, format);
    vfprintf(report, format, arguments);
    va_end(arguments);
}

extern void run_cpuid(vc_u32 leaf, vc_u32 subleaf, vc_u32 *out);
#pragma aux run_cpuid = \
    ".586" \
    "cpuid" \
    "mov [edi], eax" \
    "mov [edi+4], ebx" \
    "mov [edi+8], ecx" \
    "mov [edi+12], edx" \
    parm [eax] [ecx] [edi] modify [eax ebx ecx edx];

static int read_physical(vc_u32 address, void *out, vc_u32 bytes)
{
    vc_u8 *to = (vc_u8 *)out;

    while (bytes) {
        /* One page at a time: the VxD refuses more. */
        DWORD part = bytes > 4096 ? 4096 : bytes;
        DWORD got = 0;

        if (!DeviceIoControl(vxd, VCSURVEY_DIOC_READ, &address, sizeof address,
                             to, part, &got, NULL)) {
            return 0;
        }
        address += part;
        to += part;
        bytes -= part;
    }
    return 1;
}

static void show_list(const char *name, const struct vc_cpu_list *list)
{
    vc_u32 i;

    say("%s: %lu processors, %lu left out, APIC at %08lX\n", name, list->count,
        list->dropped, list->apic_address);
    for (i = 0; i < list->count; i++) {
        say("  APIC ID %3u %s%s\n", list->apic_id[i],
            (list->flags[i] & VC_CPU_ENABLED) ? "enabled" : "DISABLED",
            (list->flags[i] & VC_CPU_BOOT) ? ", boot processor" : "");
    }
}

static vc_u32 survey_cpuid(void)
{
    struct vc_cpuid c;
    vc_u32 r[4];
    vc_u32 brand[13];
    vc_u32 bits;
    char vendor[13];

    memset(&c, 0, sizeof c);
    run_cpuid(0, 0, r);
    c.max_leaf = r[0];
    c.vendor[0] = r[1];
    c.vendor[1] = r[3];
    c.vendor[2] = r[2];
    memcpy(vendor, c.vendor, 12);
    vendor[12] = 0;
    run_cpuid(1, 0, c.leaf1);
    if (c.max_leaf >= 4) {
        run_cpuid(4, 0, r);
        c.leaf4_eax = r[0];
    }
    if (c.max_leaf >= 11) {
        run_cpuid(11, 0, c.leaf0b);
    }
    run_cpuid(0x80000000ul, 0, r);
    if (r[0] >= 0x80000000ul && r[0] < 0x80010000ul) {
        c.amd_max_leaf = r[0];
    }
    memset(brand, 0, sizeof brand);
    if (c.amd_max_leaf >= 0x80000004ul) {
        run_cpuid(0x80000002ul, 0, brand);
        run_cpuid(0x80000003ul, 0, brand + 4);
        run_cpuid(0x80000004ul, 0, brand + 8);
    }
    if (c.amd_max_leaf >= 0x80000008ul) {
        run_cpuid(0x80000008ul, 0, r);
        c.amd_leaf8_ecx = r[2];
    }
    if (c.amd_max_leaf >= 0x8000001Eul) {
        run_cpuid(0x8000001Eul, 0, r);
        c.amd_leaf1e_ebx = r[1];
    }
    bits = vc_thread_bits(&c);

    say("CPU: %s, %s\n", vendor, (char *)brand);
    say("CPUID: max leaf %lX / %lX, leaf 1 %08lX %08lX %08lX %08lX\n", c.max_leaf,
        c.amd_max_leaf, c.leaf1[0], c.leaf1[1], c.leaf1[2], c.leaf1[3]);
    say("CPUID: leaf 4 %08lX, leaf B %08lX %08lX %08lX %08lX, 8000001E %08lX\n",
        c.leaf4_eax, c.leaf0b[0], c.leaf0b[1], c.leaf0b[2], c.leaf0b[3],
        c.amd_leaf1e_ebx);
    say("This processor: APIC ID %lu. Thread bits in an APIC ID: %lu\n",
        c.leaf1[1] >> 24, bits);
    say("MONITOR/MWAIT: %s\n", (c.leaf1[2] & 8) ? "yes" : "no");
    if ((c.leaf1[2] & 8) && c.max_leaf >= 5) {
        run_cpuid(5, 0, r);
        say("MWAIT: smallest line %lu, largest %lu, extensions %lX, states %08lX\n",
            r[0] & 0xFFFF, r[1] & 0xFFFF, r[2], r[3]);
    }
    memset(r, 0, sizeof r);
    if (c.max_leaf >= 7) {
        run_cpuid(7, 0, r);
    }
    say("Processor has: SSE %s, SSE2 %s, AVX %s, AVX2 %s, FMA %s, XSAVE %s\n",
        (c.leaf1[3] & 0x2000000ul) ? "yes" : "no",
        (c.leaf1[3] & 0x4000000ul) ? "yes" : "no",
        (c.leaf1[2] & 0x10000000ul) ? "yes" : "no", (r[1] & 0x20) ? "yes" : "no",
        (c.leaf1[2] & 0x1000) ? "yes" : "no",
        (c.leaf1[2] & 0x4000000ul) ? "yes" : "no");
    return bits;
}

static void survey_registers(void)
{
    struct vcsurvey_registers r;
    DWORD got = 0;
    vc_u32 i;

    memset(&r, 0, sizeof r);
    if (!DeviceIoControl(vxd, VCSURVEY_DIOC_REGISTERS, NULL, 0, &r, sizeof r,
                         &got, NULL) || got != sizeof r) {
        say("Registers: not read, error %lu\n", GetLastError());
        return;
    }
    say("CR0 %08lX  CR3 %08lX  CR4 %08lX\n", r.cr0, r.cr3, r.cr4);
    say("Windows has enabled: SSE %s, SSE exceptions %s, XSAVE %s\n",
        (r.cr4 & 0x200) ? "yes" : "no", (r.cr4 & 0x400) ? "yes" : "no",
        (r.cr4 & 0x40000ul) ? "yes" : "no");
    if (r.have & VCSURVEY_HAVE_APIC) {
        say("MSR 1B: %08lX%08lX: local APIC %s, %s, %sboot processor\n",
            r.apic_base[1], r.apic_base[0],
            (r.apic_base[0] & 0x800) ? "ON" : "off",
            (r.apic_base[0] & 0x400) ? "x2APIC MODE" : "xAPIC mode",
            (r.apic_base[0] & 0x100) ? "" : "NOT the ");
    } else {
        say("MSR 1B: not present\n");
    }
    if (r.have & VCSURVEY_HAVE_APIC_REGISTERS) {
        say("APIC: ID %08lX version %08lX spurious %08lX LINT0 %08lX LINT1 %08lX\n",
            r.apic_id, r.apic_version, r.apic_spurious, r.apic_lint0, r.apic_lint1);
    }
    if (r.have & VCSURVEY_HAVE_PAT) {
        say("PAT: %08lX%08lX\n", r.pat[1], r.pat[0]);
    }
    if (r.have & VCSURVEY_HAVE_MTRR) {
        say("MTRR: capabilities %08lX, default %08lX\n", r.mtrr_cap[0],
            r.mtrr_default[0]);
        for (i = 0; i < 8; i++) {
            if (r.mtrr[i * 2 + 1][0] & 0x800) {
                say("  range %lu: base %lX%08lX mask %lX%08lX\n", i,
                    r.mtrr[i * 2][1], r.mtrr[i * 2][0], r.mtrr[i * 2 + 1][1],
                    r.mtrr[i * 2 + 1][0]);
            }
        }
    }
}

/* The structures live in the first KB of the EBDA, the last KB of base
 * memory, or the BIOS at E0000 (RSDP) or F0000 (MP). One read covers all. */
static vc_u8 low_memory[0x100000];
static vc_u8 table[0x10000];

static void survey_tables(void)
{
    struct vc_cpu_list list;
    static const vc_u32 places[][2] = {
        { 0x9FC00ul, 0x400ul }, { 0x7FC00ul, 0x400ul }, { 0xE0000ul, 0x20000ul }
    };
    vc_u32 at = VC_NOT_FOUND;
    vc_u32 found;
    vc_u32 address;
    vc_u32 length;
    vc_u32 i;
    vc_u32 ebda;

    if (!read_physical(0x400, low_memory + 0x400, 0x100) ||
        !read_physical(0x7F000ul, low_memory + 0x7F000ul, 0x21000ul) ||
        !read_physical(0xE0000ul, low_memory + 0xE0000ul, 0x20000ul)) {
        say("BIOS memory: not read, error %lu\n", GetLastError());
        return;
    }
    ebda = ((vc_u32)low_memory[0x40E] | ((vc_u32)low_memory[0x40F] << 8)) << 4;
    say("EBDA at %05lX, base memory %u KB\n", ebda,
        low_memory[0x413] | (low_memory[0x414] << 8));

    if (ebda >= 0x7F000ul && ebda <= 0x9FC00ul) {
        found = vc_find_mp_pointer(low_memory + ebda, 0x400);
        if (found != VC_NOT_FOUND) {
            at = ebda + found;
        }
    }
    for (i = 0; i < 3 && at == VC_NOT_FOUND; i++) {
        found = vc_find_mp_pointer(low_memory + places[i][0], places[i][1]);
        if (found != VC_NOT_FOUND) {
            at = places[i][0] + found;
        }
    }
    if (at == VC_NOT_FOUND) {
        say("MP table: none\n");
    } else {
        address = vc_mp_table_address(low_memory + at);
        say("MP pointer at %05lX, table at %08lX\n", at, address);
        length = 0;
        if (address && read_physical(address, table, 64)) {
            length = vc_mp_table_length(table);
        }
        if (length && length <= sizeof table &&
            read_physical(address, table, length) &&
            vc_read_mp_table(table, length, &list)) {
            show_list("MP table", &list);
        } else {
            say("MP table: not usable (length %lu)\n", length);
        }
    }

    at = VC_NOT_FOUND;
    if (ebda >= 0x7F000ul && ebda <= 0x9FC00ul) {
        found = vc_find_rsdp(low_memory + ebda, 0x400);
        if (found != VC_NOT_FOUND) {
            at = ebda + found;
        }
    }
    if (at == VC_NOT_FOUND) {
        /* The EBDA word can point elsewhere once DOS has moved the EBDA. */
        found = vc_find_rsdp(low_memory + 0x9FC00ul, 0x400);
        if (found != VC_NOT_FOUND) {
            at = 0x9FC00ul + found;
        }
    }
    if (at == VC_NOT_FOUND) {
        found = vc_find_rsdp(low_memory + 0xE0000ul, 0x20000ul);
        if (found != VC_NOT_FOUND) {
            at = 0xE0000ul + found;
        }
    }
    if (at == VC_NOT_FOUND) {
        say("ACPI: none\n");
        return;
    }
    address = vc_rsdt_address(low_memory + at);
    say("ACPI pointer at %05lX, RSDT at %08lX\n", at, address);
    length = 0;
    if (address && read_physical(address, table, 64)) {
        length = vc_acpi_table_length(table, "RSDT");
    }
    if (length < 36 || length > 4096 || !read_physical(address, table, length)) {
        say("RSDT: not usable (length %lu)\n", length);
        return;
    }
    for (i = 36; i + 4 <= length; i += 4) {
        static vc_u8 entry[0x10000];
        vc_u32 madt_length;

        memcpy(&address, table + i, 4);
        if (!read_physical(address, entry, 64)) {
            continue;
        }
        say("  ACPI table %.4s at %08lX\n", (char *)entry, address);
        madt_length = vc_acpi_table_length(entry, "APIC");
        if (madt_length && madt_length <= sizeof entry &&
            read_physical(address, entry, madt_length)) {
            if (vc_read_madt(entry, madt_length, &list)) {
                show_list("ACPI MADT", &list);
            } else {
                say("ACPI MADT: not usable (length %lu)\n", madt_length);
            }
        }
    }
}

int main(void)
{
    OSVERSIONINFO os;
    char path[MAX_PATH];
    char *name;
    int result = 0;

    /* Files go beside the program, whatever folder it was started from. */
    GetModuleFileName(NULL, path, sizeof path);
    name = strrchr(path, '\\');
    if (name) {
        *name = 0;
        SetCurrentDirectory(path);
    }
    report = fopen("VCSURVEY.TXT", "w");
    if (!report) {
        return 2;
    }
    os.dwOSVersionInfoSize = sizeof os;
    GetVersionEx(&os);
    say("VelocityCore survey %s, %s\n", VC_VERSION_STRING, VC_BUILD_ID);
    say("Windows %lu.%lu build %lu %s\n", os.dwMajorVersion, os.dwMinorVersion,
        os.dwBuildNumber & 0xFFFF, os.szCSDVersion);
    survey_cpuid();

    vxd = CreateFile("\\\\.\\VCSURVEY.VXD", 0, 0, NULL, 0,
                     FILE_FLAG_DELETE_ON_CLOSE, NULL);
    if (vxd == INVALID_HANDLE_VALUE) {
        say("VCSURVEY.VXD did not load, error %lu\n", GetLastError());
        result = 1;
    } else {
        survey_registers();
        survey_tables();
        CloseHandle(vxd);
    }
    say("End of survey\n");
    fclose(report);
    return result;
}
