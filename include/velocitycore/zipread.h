/*
 * Reading a zip archive held whole in memory, for the updater.
 *
 * VCUPDATE.EXE downloads a release zip (about 250 KB, made by scripts\package.ps1
 * with Compress-Archive), checks its SHA-256 against the signed release file, then
 * extracts the files.
 * The SHA-256 makes an attacker-crafted archive unlikely, not impossible -
 * a mistake in the signing is possible - so this code assumes
 * nothing about the bytes: every offset and length is validated against the
 * buffer before use, and anything unexpected is refused with a reason.
 *
 * Deliberately narrow, from PKWARE's APPNOTE.TXT: one disk, no zip64, no
 * encryption, methods 0 (stored) and 8 (deflate) only. Sizes and CRC come
 * from the central directory, so a member written with a data descriptor
 * (general purpose flag bit 3) reads like any other. Pure: no I/O, no
 * allocation, no C runtime.
 */
#ifndef VELOCITYCORE_ZIPREAD_H
#define VELOCITYCORE_ZIPREAD_H

#include "velocitycore/signed.h"
#include "velocitycore/inflate.h"

#define VC_ZIP_OK            ((vc_u16)0u)
#define VC_ZIP_BAD_ARGUMENT  ((vc_u16)1u)  /* null pointer passed */
#define VC_ZIP_NO_END        ((vc_u16)2u)  /* no end of central directory record */
#define VC_ZIP_BAD_END       ((vc_u16)3u)  /* EOCD fields point outside the archive */
#define VC_ZIP_MULTI_DISK    ((vc_u16)4u)  /* a spanned or split archive */
#define VC_ZIP_ZIP64         ((vc_u16)5u)  /* a zip64 marker value */
#define VC_ZIP_BAD_CENTRAL   ((vc_u16)6u)  /* a central directory record is malformed */
#define VC_ZIP_BAD_INDEX     ((vc_u16)7u)  /* index past the last entry */
#define VC_ZIP_NOT_FOUND     ((vc_u16)8u)  /* no entry of that name */
#define VC_ZIP_DUPLICATE     ((vc_u16)9u)  /* more than one entry of that name */
#define VC_ZIP_UNSAFE_NAME   ((vc_u16)10u) /* requested name fails vc_zip_name_is_safe */
#define VC_ZIP_ENCRYPTED     ((vc_u16)11u) /* flag bit 0, 6 or 13 */
#define VC_ZIP_BAD_METHOD    ((vc_u16)12u) /* neither stored nor deflate */
#define VC_ZIP_BAD_LOCAL     ((vc_u16)13u) /* local header malformed or disagrees */
#define VC_ZIP_NAME_MISMATCH ((vc_u16)14u) /* local and central names differ */
#define VC_ZIP_OUTPUT_FULL   ((vc_u16)15u) /* capacity below the declared size */
#define VC_ZIP_BAD_DATA      ((vc_u16)16u) /* the deflate stream is malformed */
#define VC_ZIP_BAD_SIZE      ((vc_u16)17u) /* data is not the declared size */
#define VC_ZIP_BAD_CRC       ((vc_u16)18u) /* data does not match the declared CRC */

/*
 * Name length limits for vc_zip_name_is_safe. The 8.3 limit is what
 * vc_zip_find and vc_zip_extract_named apply: the updater writes into a
 * Windows 9x directory and WININIT.INI renames take short names. The long
 * limit is for host tools only.
 */
#define VC_ZIP_NAME_MAX_8_3  ((vc_u16)12u)
#define VC_ZIP_NAME_MAX_LONG ((vc_u16)255u)

/* An opened archive. Fill with vc_zip_open; callers only read it. */
struct vc_zip {
    const vc_u8 *data;
    vc_u32 length;
    vc_u32 directory_offset;
    vc_u32 directory_size;
    vc_u16 entry_count;
};

/*
 * One central directory entry. name points into the archive buffer and is
 * NOT terminated; name_length bytes of it are the stored name, unchecked
 * for safety until someone asks.
 */
struct vc_zip_entry {
    vc_u16 index;
    vc_u16 flags;
    vc_u16 method;
    vc_u16 name_length;
    const vc_u8 *name;
    vc_u32 crc32;
    vc_u32 compressed_size;
    vc_u32 uncompressed_size;
    vc_u32 local_offset;
};

/*
 * Find the end of central directory record and check the whole central
 * directory: every record well-formed and inside it, exactly entry_count of
 * them, nothing left over. An archive that opens can then be walked without
 * surprises; extraction checks each member's own bytes again.
 */
vc_u16 vc_zip_open(struct vc_zip *zip, const vc_u8 *data, vc_u32 length);

/* Entry index (0 .. entry_count - 1), in central directory order. */
vc_u16 vc_zip_entry_at(const struct vc_zip *zip,
                         vc_u16 index,
                         struct vc_zip_entry *entry);

/*
 * The one entry whose name equals name, ASCII case-insensitively. name is a
 * NUL-terminated string that must itself pass vc_zip_name_is_safe with the
 * 8.3 limit. Two matching entries are refused rather than one picked.
 */
vc_u16 vc_zip_find(const struct vc_zip *zip,
                     const char *name,
                     struct vc_zip_entry *entry);

/*
 * Extract entry index into output. The capacity must hold the declared
 * uncompressed size; *output_length is the number of bytes written (zero on
 * any failure before decoding began). On success the bytes are exactly the
 * declared size and match the declared CRC-32. state is scratch for the
 * deflate decoder, about 1.5 KB, supplied so this works on a small stack.
 */
vc_u16 vc_zip_extract(const struct vc_zip *zip,
                        vc_u16 index,
                        struct vc_inflate_state *state,
                        vc_u8 *output,
                        vc_u32 output_capacity,
                        vc_u32 *output_length);

/* vc_zip_find, then vc_zip_extract. */
vc_u16 vc_zip_extract_named(const struct vc_zip *zip,
                              const char *name,
                              struct vc_inflate_state *state,
                              vc_u8 *output,
                              vc_u32 output_capacity,
                              vc_u32 *output_length);

/*
 * Whether a name may become a file in the target directory.
 *
 * Refused: empty or longer than max_length; any '/', '\', ':' (no paths, no
 * drive letters, no NTFS streams); any "..", a lone "." or a trailing '.'
 * (Windows drops trailing dots, so "A.TXT." would land on "A.TXT"); space,
 * control characters and bytes above 0x7E; the wildcard and redirection
 * characters * ? " < > |; and the DOS device names CON, PRN, AUX, NUL,
 * CLOCK$, COM1-COM9 and LPT1-LPT9 with or without an extension, which on
 * Windows 9x open the device instead of a file.
 *
 * It does not enforce the 8.3 shape (eight, dot, three) - only the length.
 */
vc_u16 vc_zip_name_is_safe(const vc_u8 *name,
                             vc_u16 length,
                             vc_u16 max_length);

/*
 * Our packages have everything in one folder, VelocityCore, and Windows PowerShell
 * writes its name with a backslash. Gives the file's own name, 8.3 at most, without
 * that folder. VC_FALSE for any other path and for a name that is not safe.
 */
vc_u16 vc_zip_package_name(const struct vc_zip_entry *entry, char name[13]);

#endif /* VELOCITYCORE_ZIPREAD_H */
