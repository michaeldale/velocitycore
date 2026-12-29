/*
 * The signed release file. See release.h. No C library.
 */
#include "velocitycore/release.h"
#include "velocitycore/update.h"
#include "velocitycore/ed25519.h"

#define VC_RELEASE_SECTION    "VelocityCoreRelease"
#define VC_RELEASE_SIGNATURE  "[Signature]"
#define VC_RELEASE_KEY_NAME   "Ed25519="
#define VC_RELEASE_SIG_HEX    128u
/* "Family." and the longest family name, as a section name. */
#define VC_RELEASE_SECTION_MAX (8u + VC_RELEASE_FAMILY_MAX)

static vc_s32 vc_release_hex_value(char value)
{
    if (value >= '0' && value <= '9') {
        return value - '0';
    }
    if (value >= 'a' && value <= 'f') {
        return value - 'a' + 10;
    }
    if (value >= 'A' && value <= 'F') {
        return value - 'A' + 10;
    }
    return -1;
}

static vc_u16 vc_release_hex_bytes(const char *hex, vc_u8 *bytes,
                                     vc_u32 count)
{
    vc_u32 index;

    for (index = 0u; index < count; ++index) {
        vc_s32 high = vc_release_hex_value(hex[index * 2u]);
        vc_s32 low;

        if (high < 0) {
            return VC_FALSE;
        }
        low = vc_release_hex_value(hex[index * 2u + 1u]);
        if (low < 0) {
            return VC_FALSE;
        }
        bytes[index] = (vc_u8)((high << 4) | low);
    }
    return hex[count * 2u] == '\0' ? VC_TRUE : VC_FALSE;
}

vc_u16 vc_release_hex_digest(const char *hex, vc_u8 digest[32])
{
    return vc_release_hex_bytes(hex, digest, 32u);
}

/* Whether text at position starts the given literal. */
static vc_u16 vc_release_at(const char *text, vc_u32 length,
                              vc_u32 position, const char *literal)
{
    vc_u32 index;

    for (index = 0u; literal[index] != '\0'; ++index) {
        if (position + index >= length ||
            text[position + index] != literal[index]) {
            return VC_FALSE;
        }
    }
    return VC_TRUE;
}

vc_u16 vc_release_verify(const char *text, vc_u32 length,
                           const vc_u8 public_key[32],
                           vc_u32 *signed_length)
{
    vc_u32 position;
    vc_u32 section = 0xFFFFFFFFul;
    vc_u32 hex_start;
    vc_u32 hex_length = 0u;
    char hex[VC_RELEASE_SIG_HEX + 1u];
    vc_u8 signature[64];

    for (position = 0u; position < length; ++position) {
        if (text[position] == '\0') {
            return VC_FALSE;
        }
        /* [Signature] at the start of a line, exactly once. */
        if ((position == 0u || text[position - 1u] == '\n') &&
            vc_release_at(text, length, position, VC_RELEASE_SIGNATURE)) {
            if (section != 0xFFFFFFFFul) {
                return VC_FALSE;
            }
            section = position;
        }
    }
    if (section == 0xFFFFFFFFul) {
        return VC_FALSE;
    }

    /* The section line, its line end, then Ed25519=<hex> and at most one
     * line end: the whole remainder of the file, nothing else. */
    position = section + sizeof(VC_RELEASE_SIGNATURE) - 1u;
    if (position < length && text[position] == '\r') {
        ++position;
    }
    if (position >= length || text[position] != '\n') {
        return VC_FALSE;
    }
    ++position;
    if (!vc_release_at(text, length, position, VC_RELEASE_KEY_NAME)) {
        return VC_FALSE;
    }
    hex_start = position + sizeof(VC_RELEASE_KEY_NAME) - 1u;
    while (hex_start + hex_length < length &&
           text[hex_start + hex_length] != '\r' &&
           text[hex_start + hex_length] != '\n') {
        if (hex_length == VC_RELEASE_SIG_HEX) {
            return VC_FALSE;
        }
        hex[hex_length] = text[hex_start + hex_length];
        ++hex_length;
    }
    if (hex_length != VC_RELEASE_SIG_HEX) {
        return VC_FALSE;
    }
    hex[hex_length] = '\0';
    position = hex_start + hex_length;
    if (position < length && text[position] == '\r') {
        ++position;
    }
    if (position < length && text[position] == '\n') {
        ++position;
    }
    if (position != length) {
        return VC_FALSE;
    }
    if (!vc_release_hex_bytes(hex, signature, 64u)) {
        return VC_FALSE;
    }
    if (!vc_ed25519_verify(signature, public_key, (const vc_u8 *)text,
                            section)) {
        return VC_FALSE;
    }
    *signed_length = section;
    return VC_TRUE;
}

/* A plain file name: letters, digits, dot, hyphen, underscore, and no
 * leading dot, so it cannot name a directory or climb out of one. */
static vc_u16 vc_release_plain_name(const char *name)
{
    vc_u32 index;

    if (name[0] == '\0' || name[0] == '.') {
        return VC_FALSE;
    }
    for (index = 0u; name[index] != '\0'; ++index) {
        char value = name[index];

        if (!((value >= 'A' && value <= 'Z') ||
              (value >= 'a' && value <= 'z') ||
              (value >= '0' && value <= '9') ||
              value == '.' || value == '-' || value == '_')) {
            return VC_FALSE;
        }
    }
    return VC_TRUE;
}

static vc_u16 vc_release_parse_u32(const char *text, vc_u32 *value)
{
    vc_u32 result = 0u;

    if (*text == '\0') {
        return VC_FALSE;
    }
    for (; *text != '\0'; ++text) {
        if (*text < '0' || *text > '9' || result > 0x19999998ul) {
            return VC_FALSE;
        }
        result = result * 10u + (vc_u32)(*text - '0');
    }
    *value = result;
    return VC_TRUE;
}

vc_u16 vc_release_read(const char *text, vc_u32 signed_length,
                         const char *app, const char *family,
                         struct vc_release_info *info)
{
    /* Room for the longest field read through it: 64 hex digits. */
    char value[72];
    char section[VC_RELEASE_SECTION_MAX];
    vc_u32 major;
    vc_u32 minor;
    vc_u32 patch;
    vc_u32 index;

    if (!vc_update_ini_value(text, signed_length, VC_RELEASE_SECTION,
                              "Schema", value, sizeof(value)) ||
        value[0] != VC_RELEASE_SCHEMA[0] || value[1] != '\0') {
        return VC_FALSE;
    }
    if (!vc_update_ini_value(text, signed_length, VC_RELEASE_SECTION,
                              "App", value, sizeof(value))) {
        return VC_FALSE;
    }
    for (index = 0u; app[index] != '\0' && value[index] == app[index];
         ++index) {
    }
    if (app[index] != '\0' || value[index] != '\0') {
        return VC_FALSE;
    }
    if (!vc_update_ini_value(text, signed_length, VC_RELEASE_SECTION,
                              "Version", info->version,
                              sizeof(info->version)) ||
        !vc_update_version_parse(info->version, &major, &minor, &patch)) {
        return VC_FALSE;
    }
    if (!vc_update_ini_value(text, signed_length, VC_RELEASE_SECTION,
                              "Build", info->build, sizeof(info->build))) {
        info->build[0] = '\0';
    }

    /* [Family.<family>]: checked as a plain name before it becomes part
     * of a lookup. */
    if (!vc_release_plain_name(family)) {
        return VC_FALSE;
    }
    section[0] = '\0';
    {
        static const char prefix[] = "Family.";
        vc_u32 used = 0u;

        for (index = 0u; prefix[index] != '\0'; ++index) {
            section[used++] = prefix[index];
        }
        for (index = 0u; family[index] != '\0'; ++index) {
            if (used + 1u >= sizeof(section)) {
                return VC_FALSE;
            }
            section[used++] = family[index];
        }
        section[used] = '\0';
    }
    if (!vc_update_ini_value(text, signed_length, section, "File",
                              info->file, sizeof(info->file)) ||
        !vc_release_plain_name(info->file)) {
        return VC_FALSE;
    }
    if (!vc_update_ini_value(text, signed_length, section, "Size", value,
                              sizeof(value)) ||
        !vc_release_parse_u32(value, &info->size) || info->size == 0u) {
        return VC_FALSE;
    }
    if (!vc_update_ini_value(text, signed_length, section, "Sha256", value,
                              sizeof(value)) ||
        !vc_release_hex_digest(value, info->sha256)) {
        return VC_FALSE;
    }
    return VC_TRUE;
}
