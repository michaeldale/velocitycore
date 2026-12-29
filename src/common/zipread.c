/*
 * Zip reading over one in-memory buffer, from PKWARE's APPNOTE.TXT. See
 * include\velocitycore\zipread.h for scope and promises.
 *
 * Every helper that reads a field is handed an offset already proven to have
 * the field's bytes behind it; the proofs are the subtractions in front of
 * each read, written as "remaining < needed" so that no sum can wrap.
 */
#include "velocitycore/zipread.h"
#include "velocitycore/crc32.h"

/* APPNOTE.TXT 4.3.16: end of central directory record. 22 fixed bytes and a
 * comment of up to 65535, so the record starts in the last 65557 bytes. */
#define VC_ZIP_END_SIGNATURE   ((vc_u32)0x06054B50ul)
#define VC_ZIP_END_FIXED       ((vc_u32)22ul)
#define VC_ZIP_END_SEARCH      ((vc_u32)65557ul)

/* APPNOTE.TXT 4.3.12: central directory file header, 46 fixed bytes. */
#define VC_ZIP_CENTRAL_SIGNATURE ((vc_u32)0x02014B50ul)
#define VC_ZIP_CENTRAL_FIXED     ((vc_u32)46ul)

/* APPNOTE.TXT 4.3.7: local file header, 30 fixed bytes. */
#define VC_ZIP_LOCAL_SIGNATURE ((vc_u32)0x04034B50ul)
#define VC_ZIP_LOCAL_FIXED     ((vc_u32)30ul)

/* APPNOTE.TXT 4.4.4: general purpose flags that mean the data is encrypted -
 * bit 0 traditional/strong, bit 6 strong, bit 13 masked local header. */
#define VC_ZIP_FLAGS_ENCRYPTED ((vc_u16)0x2041u)

/* APPNOTE.TXT 4.4.5: compression methods accepted. */
#define VC_ZIP_METHOD_STORED  ((vc_u16)0u)
#define VC_ZIP_METHOD_DEFLATE ((vc_u16)8u)

/* APPNOTE.TXT 4.4.1.4 / 4.5.3: a field at its maximum means "see zip64". */
#define VC_ZIP_U16_SATURATED ((vc_u16)0xFFFFu)
#define VC_ZIP_U32_SATURATED ((vc_u32)0xFFFFFFFFul)

static vc_u16 vc_zip_read16(const vc_u8 *bytes)
{
    return (vc_u16)((vc_u16)bytes[0] | ((vc_u16)bytes[1] << 8));
}

static vc_u32 vc_zip_read32(const vc_u8 *bytes)
{
    return (vc_u32)bytes[0] | ((vc_u32)bytes[1] << 8) |
           ((vc_u32)bytes[2] << 16) | ((vc_u32)bytes[3] << 24);
}

static vc_u8 vc_zip_ascii_upper(vc_u8 c)
{
    if (c >= (vc_u8)'a' && c <= (vc_u8)'z') {
        return (vc_u8)(c - ((vc_u8)'a' - (vc_u8)'A'));
    }
    return c;
}

static vc_u16 vc_zip_same_name(const vc_u8 *a,
                                 const vc_u8 *b,
                                 vc_u16 length)
{
    vc_u16 i;

    for (i = 0u; i < length; ++i) {
        if (vc_zip_ascii_upper(a[i]) != vc_zip_ascii_upper(b[i])) {
            return VC_FALSE;
        }
    }
    return VC_TRUE;
}

/*
 * Decode the central directory record at offset, which must end at or before
 * end. *next is where the following record starts.
 */
static vc_u16 vc_zip_read_central(const struct vc_zip *zip,
                                    vc_u32 offset,
                                    vc_u32 end,
                                    vc_u16 index,
                                    struct vc_zip_entry *entry,
                                    vc_u32 *next)
{
    const vc_u8 *record;
    vc_u32 record_length;

    if (offset > end || end - offset < VC_ZIP_CENTRAL_FIXED) {
        return VC_ZIP_BAD_CENTRAL;
    }
    record = zip->data + offset;
    if (vc_zip_read32(record) != VC_ZIP_CENTRAL_SIGNATURE) {
        return VC_ZIP_BAD_CENTRAL;
    }

    /* Fixed part plus name, extra field and comment: at most 46 + 3 * 65535,
     * so the sum cannot wrap. */
    record_length = VC_ZIP_CENTRAL_FIXED +
                    (vc_u32)vc_zip_read16(record + 28) +
                    (vc_u32)vc_zip_read16(record + 30) +
                    (vc_u32)vc_zip_read16(record + 32);
    if (end - offset < record_length) {
        return VC_ZIP_BAD_CENTRAL;
    }

    entry->index = index;
    entry->flags = vc_zip_read16(record + 8);
    entry->method = vc_zip_read16(record + 10);
    entry->crc32 = vc_zip_read32(record + 16);
    entry->compressed_size = vc_zip_read32(record + 20);
    entry->uncompressed_size = vc_zip_read32(record + 24);
    entry->name_length = vc_zip_read16(record + 28);
    entry->name = record + VC_ZIP_CENTRAL_FIXED;
    entry->local_offset = vc_zip_read32(record + 42);

    if (vc_zip_read16(record + 34) != 0u) {
        return VC_ZIP_MULTI_DISK;
    }
    if (entry->compressed_size == VC_ZIP_U32_SATURATED ||
        entry->uncompressed_size == VC_ZIP_U32_SATURATED ||
        entry->local_offset == VC_ZIP_U32_SATURATED) {
        return VC_ZIP_ZIP64;
    }

    *next = offset + record_length;
    return VC_ZIP_OK;
}

/*
 * Walk the central directory to entry index. With index equal to the entry
 * count this checks the whole directory instead: every record must decode
 * and the last must end exactly where the directory does.
 */
static vc_u16 vc_zip_walk(const struct vc_zip *zip,
                            vc_u16 index,
                            struct vc_zip_entry *entry)
{
    vc_u32 offset;
    vc_u32 end;
    vc_u32 next;
    vc_u16 i;
    vc_u16 status;

    offset = zip->directory_offset;
    end = zip->directory_offset + zip->directory_size;
    for (i = 0u; i < zip->entry_count; ++i) {
        status = vc_zip_read_central(zip, offset, end, i, entry, &next);
        if (status != VC_ZIP_OK) {
            return status;
        }
        if (i == index) {
            return VC_ZIP_OK;
        }
        offset = next;
    }
    if (offset != end) {
        return VC_ZIP_BAD_CENTRAL;
    }
    return VC_ZIP_OK;
}

vc_u16 vc_zip_open(struct vc_zip *zip, const vc_u8 *data, vc_u32 length)
{
    struct vc_zip_entry scratch;
    const vc_u8 *end_record;
    vc_u32 position;
    vc_u32 floor;
    vc_u32 directory_offset;
    vc_u32 directory_size;
    vc_u16 entries_here;
    vc_u16 entries_total;
    vc_u16 found;

    if (zip == 0 || data == 0) {
        return VC_ZIP_BAD_ARGUMENT;
    }
    zip->data = data;
    zip->length = length;
    zip->directory_offset = 0ul;
    zip->directory_size = 0ul;
    zip->entry_count = 0u;
    if (length < VC_ZIP_END_FIXED) {
        return VC_ZIP_NO_END;
    }

    /*
     * Search backwards for the signature. A candidate counts only if its
     * comment length runs exactly to the end of the buffer: the signature's
     * four bytes can occur by chance inside a comment, but a chance match
     * that also describes the bytes after it correctly is far less likely,
     * and trailing junk after a real record is not something .NET writes.
     */
    floor = 0ul;
    if (length > VC_ZIP_END_SEARCH) {
        floor = length - VC_ZIP_END_SEARCH;
    }
    position = length - VC_ZIP_END_FIXED;
    found = VC_FALSE;
    for (;;) {
        end_record = data + position;
        if (vc_zip_read32(end_record) == VC_ZIP_END_SIGNATURE &&
            (vc_u32)vc_zip_read16(end_record + 20) ==
                length - position - VC_ZIP_END_FIXED) {
            found = VC_TRUE;
            break;
        }
        if (position == floor) {
            break;
        }
        --position;
    }
    if (found != VC_TRUE) {
        return VC_ZIP_NO_END;
    }

    /* Disk numbers zero and the per-disk count equal to the total, or this
     * is one piece of a spanned set. */
    entries_here = vc_zip_read16(end_record + 8);
    entries_total = vc_zip_read16(end_record + 10);
    directory_size = vc_zip_read32(end_record + 12);
    directory_offset = vc_zip_read32(end_record + 16);
    if (entries_total == VC_ZIP_U16_SATURATED ||
        entries_here == VC_ZIP_U16_SATURATED ||
        directory_size == VC_ZIP_U32_SATURATED ||
        directory_offset == VC_ZIP_U32_SATURATED) {
        return VC_ZIP_ZIP64;
    }
    if (vc_zip_read16(end_record + 4) != 0u ||
        vc_zip_read16(end_record + 6) != 0u ||
        entries_here != entries_total) {
        return VC_ZIP_MULTI_DISK;
    }

    /* The directory lies wholly before the end record. */
    if (directory_offset > position ||
        position - directory_offset < directory_size) {
        return VC_ZIP_BAD_END;
    }

    zip->directory_offset = directory_offset;
    zip->directory_size = directory_size;
    zip->entry_count = entries_total;
    return vc_zip_walk(zip, entries_total, &scratch);
}

vc_u16 vc_zip_entry_at(const struct vc_zip *zip,
                         vc_u16 index,
                         struct vc_zip_entry *entry)
{
    if (zip == 0 || entry == 0 || zip->data == 0) {
        return VC_ZIP_BAD_ARGUMENT;
    }
    if (index >= zip->entry_count) {
        return VC_ZIP_BAD_INDEX;
    }
    return vc_zip_walk(zip, index, entry);
}

vc_u16 vc_zip_find(const struct vc_zip *zip,
                     const char *name,
                     struct vc_zip_entry *entry)
{
    struct vc_zip_entry candidate;
    const vc_u8 *wanted;
    vc_u16 length;
    vc_u16 index;
    vc_u16 matches;
    vc_u16 status;

    if (zip == 0 || name == 0 || entry == 0 || zip->data == 0) {
        return VC_ZIP_BAD_ARGUMENT;
    }

    /* Measure the name, but stop one past the limit: a longer string is
     * refused without reading the rest of it. */
    wanted = (const vc_u8 *)name;
    length = 0u;
    while (length <= VC_ZIP_NAME_MAX_8_3 && wanted[length] != 0u) {
        ++length;
    }
    if (vc_zip_name_is_safe(wanted, length, VC_ZIP_NAME_MAX_8_3) !=
        VC_TRUE) {
        return VC_ZIP_UNSAFE_NAME;
    }

    matches = 0u;
    for (index = 0u; index < zip->entry_count; ++index) {
        status = vc_zip_walk(zip, index, &candidate);
        if (status != VC_ZIP_OK) {
            return status;
        }
        if (candidate.name_length != length ||
            vc_zip_same_name(candidate.name, wanted, length) != VC_TRUE) {
            continue;
        }
        ++matches;
        if (matches > 1u) {
            return VC_ZIP_DUPLICATE;
        }
        *entry = candidate;
    }
    if (matches == 0u) {
        return VC_ZIP_NOT_FOUND;
    }
    return VC_ZIP_OK;
}

vc_u16 vc_zip_extract(const struct vc_zip *zip,
                        vc_u16 index,
                        struct vc_inflate_state *state,
                        vc_u8 *output,
                        vc_u32 output_capacity,
                        vc_u32 *output_length)
{
    struct vc_zip_entry entry;
    const vc_u8 *local;
    vc_u32 local_room;
    vc_u32 header_length;
    vc_u32 data_offset;
    vc_u32 i;
    vc_u16 status;

    if (output_length == 0) {
        return VC_ZIP_BAD_ARGUMENT;
    }
    *output_length = 0ul;
    if (zip == 0 || state == 0 || (output == 0 && output_capacity != 0ul)) {
        return VC_ZIP_BAD_ARGUMENT;
    }
    status = vc_zip_entry_at(zip, index, &entry);
    if (status != VC_ZIP_OK) {
        return status;
    }

    if ((entry.flags & VC_ZIP_FLAGS_ENCRYPTED) != 0u) {
        return VC_ZIP_ENCRYPTED;
    }
    if (entry.method != VC_ZIP_METHOD_STORED &&
        entry.method != VC_ZIP_METHOD_DEFLATE) {
        return VC_ZIP_BAD_METHOD;
    }
    if (output_capacity < entry.uncompressed_size) {
        return VC_ZIP_OUTPUT_FULL;
    }

    /*
     * The local header, its name and extra field, and the data must all lie
     * before the central directory. The data's position comes from the local
     * header's own name and extra lengths (APPNOTE.TXT 4.3.7): the extra
     * field is allowed to differ from the central copy, and often does.
     */
    if (entry.local_offset > zip->directory_offset) {
        return VC_ZIP_BAD_LOCAL;
    }
    local_room = zip->directory_offset - entry.local_offset;
    if (local_room < VC_ZIP_LOCAL_FIXED) {
        return VC_ZIP_BAD_LOCAL;
    }
    local = zip->data + entry.local_offset;
    if (vc_zip_read32(local) != VC_ZIP_LOCAL_SIGNATURE) {
        return VC_ZIP_BAD_LOCAL;
    }
    header_length = VC_ZIP_LOCAL_FIXED + (vc_u32)vc_zip_read16(local + 26) +
                    (vc_u32)vc_zip_read16(local + 28);
    if (local_room < header_length) {
        return VC_ZIP_BAD_LOCAL;
    }
    if ((vc_zip_read16(local + 6) & VC_ZIP_FLAGS_ENCRYPTED) != 0u) {
        return VC_ZIP_ENCRYPTED;
    }
    if (vc_zip_read16(local + 8) != entry.method) {
        return VC_ZIP_BAD_LOCAL;
    }

    /* Byte-exact, not case-folded: the two headers describe one member, and
     * a name that differs between them is a sign of a crafted archive. */
    if (vc_zip_read16(local + 26) != entry.name_length) {
        return VC_ZIP_NAME_MISMATCH;
    }
    for (i = 0ul; i < (vc_u32)entry.name_length; ++i) {
        if (local[VC_ZIP_LOCAL_FIXED + i] != entry.name[i]) {
            return VC_ZIP_NAME_MISMATCH;
        }
    }

    if (local_room - header_length < entry.compressed_size) {
        return VC_ZIP_BAD_LOCAL;
    }
    data_offset = entry.local_offset + header_length;

    if (entry.method == VC_ZIP_METHOD_STORED) {
        if (entry.compressed_size != entry.uncompressed_size) {
            return VC_ZIP_BAD_SIZE;
        }
        for (i = 0ul; i < entry.compressed_size; ++i) {
            output[i] = zip->data[data_offset + i];
        }
        *output_length = entry.compressed_size;
    } else {
        /* Capacity is limited to the declared size, so a stream that
         * decodes to more stops at it instead of filling the caller's
         * spare room. */
        status = vc_inflate_with_state(state, zip->data + data_offset,
                                        entry.compressed_size, output,
                                        entry.uncompressed_size,
                                        output_length);
        if (status == VC_INFLATE_OUTPUT_FULL) {
            return VC_ZIP_BAD_SIZE;
        }
        if (status != VC_INFLATE_OK) {
            return VC_ZIP_BAD_DATA;
        }
        if (*output_length != entry.uncompressed_size) {
            return VC_ZIP_BAD_SIZE;
        }
    }

    if (vc_crc32(output, *output_length) != entry.crc32) {
        return VC_ZIP_BAD_CRC;
    }
    return VC_ZIP_OK;
}

vc_u16 vc_zip_extract_named(const struct vc_zip *zip,
                              const char *name,
                              struct vc_inflate_state *state,
                              vc_u8 *output,
                              vc_u32 output_capacity,
                              vc_u32 *output_length)
{
    struct vc_zip_entry entry;
    vc_u16 status;

    if (output_length == 0) {
        return VC_ZIP_BAD_ARGUMENT;
    }
    *output_length = 0ul;
    status = vc_zip_find(zip, name, &entry);
    if (status != VC_ZIP_OK) {
        return status;
    }
    return vc_zip_extract(zip, entry.index, state, output, output_capacity,
                           output_length);
}

/*
 * The device names Windows 9x resolves in any directory and with any
 * extension. Upper case; compared against the part of the name before the
 * first dot.
 */
static vc_u16 vc_zip_is_device(const vc_u8 *name, vc_u16 length)
{
    static const char *const fixed[] = { "CON", "PRN", "AUX", "NUL", "CLOCK$" };
    const char *device;
    vc_u16 stem;
    vc_u16 i;
    vc_u16 k;
    vc_u8 c;

    stem = 0u;
    while (stem < length && name[stem] != (vc_u8)'.') {
        ++stem;
    }

    for (i = 0u; i < (vc_u16)(sizeof(fixed) / sizeof(fixed[0])); ++i) {
        device = fixed[i];
        k = 0u;
        while (k < stem && device[k] != '\0' &&
               vc_zip_ascii_upper(name[k]) == (vc_u8)device[k]) {
            ++k;
        }
        if (k == stem && device[k] == '\0') {
            return VC_TRUE;
        }
    }

    /* COM1-COM9, LPT1-LPT9. */
    if (stem != 4u) {
        return VC_FALSE;
    }
    c = name[3];
    if (c < (vc_u8)'1' || c > (vc_u8)'9') {
        return VC_FALSE;
    }
    if (vc_zip_same_name(name, (const vc_u8 *)"COM", 3u) == VC_TRUE ||
        vc_zip_same_name(name, (const vc_u8 *)"LPT", 3u) == VC_TRUE) {
        return VC_TRUE;
    }
    return VC_FALSE;
}

vc_u16 vc_zip_name_is_safe(const vc_u8 *name,
                             vc_u16 length,
                             vc_u16 max_length)
{
    vc_u16 i;
    vc_u8 c;

    if (name == 0 || length == 0u || length > max_length) {
        return VC_FALSE;
    }

    for (i = 0u; i < length; ++i) {
        c = name[i];
        if (c <= (vc_u8)' ' || c > (vc_u8)'~') {
            return VC_FALSE;
        }
        if (c == (vc_u8)'/' || c == (vc_u8)'\\' || c == (vc_u8)':' ||
            c == (vc_u8)'*' || c == (vc_u8)'?' || c == (vc_u8)'"' ||
            c == (vc_u8)'<' || c == (vc_u8)'>' || c == (vc_u8)'|') {
            return VC_FALSE;
        }
        if (c == (vc_u8)'.' && i + 1u < length &&
            name[i + 1u] == (vc_u8)'.') {
            return VC_FALSE;
        }
    }

    /* Windows strips trailing dots, so "A.TXT." would name "A.TXT", and a
     * lone "." names the directory itself. */
    if (name[length - 1u] == (vc_u8)'.') {
        return VC_FALSE;
    }
    if (vc_zip_is_device(name, length) == VC_TRUE) {
        return VC_FALSE;
    }
    return VC_TRUE;
}

vc_u16 vc_zip_package_name(const struct vc_zip_entry *entry, char name[13])
{
    static const char folder[] = "VelocityCore";
    const vc_u16 skip = (vc_u16)sizeof(folder); /* with its separator */
    vc_u16 length;
    vc_u16 i;

    name[0] = '\0';
    if (entry->name_length <= skip ||
        (entry->name[skip - 1u] != '/' && entry->name[skip - 1u] != '\\')) {
        return VC_FALSE;
    }
    for (i = 0u; i + 1u < skip; ++i) {
        if (entry->name[i] != (vc_u8)folder[i]) {
            return VC_FALSE;
        }
    }
    length = (vc_u16)(entry->name_length - skip);
    if (!vc_zip_name_is_safe(entry->name + skip, length, VC_ZIP_NAME_MAX_8_3)) {
        return VC_FALSE;
    }
    for (i = 0u; i < length; ++i) {
        name[i] = (char)entry->name[skip + i];
    }
    name[length] = '\0';
    return VC_TRUE;
}
