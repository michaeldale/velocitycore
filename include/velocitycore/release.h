/*
 * The signed release file, SIGNED.TXT. scripts\sign-release.ps1 writes it.
 *
 *   [VelocityCoreRelease]
 *   Schema=1
 *   App=velocitycore
 *   Version=0.1.2
 *   Build=1a2b3c4d
 *
 *   [Family.win32]
 *   File=VelocityCore-0.1.2-win32.zip
 *   Size=213065
 *   Sha256=<64 lowercase hex>
 *
 *   [Signature]
 *   Ed25519=<128 hex>
 *
 * The signature covers every byte before the line that opens [Signature]. Nothing may
 * follow its Ed25519 line, and only the signed bytes are read, so nothing added to a
 * genuine file can change what it says.
 */
#ifndef VELOCITYCORE_RELEASE_H
#define VELOCITYCORE_RELEASE_H

#include "velocitycore/signed.h"

#define VC_RELEASE_SCHEMA "1"

/* Longest field values accepted; longer is refused, not truncated. */
#define VC_RELEASE_VERSION_MAX 16u
#define VC_RELEASE_BUILD_MAX   48u
#define VC_RELEASE_FILE_MAX    64u
#define VC_RELEASE_FAMILY_MAX  24u

struct vc_release_info {
    char version[VC_RELEASE_VERSION_MAX];
    char build[VC_RELEASE_BUILD_MAX];
    char file[VC_RELEASE_FILE_MAX];
    vc_u32 size;
    vc_u8 sha256[32];
};

/* Check the Ed25519 signature over text. On success *signed_length is the
 * number of bytes it covers, which is all the caller may parse. Refuses a
 * NUL byte anywhere, a missing or repeated [Signature] section, anything
 * after the signature line, and a bad signature. */
vc_u16 vc_release_verify(const char *text, vc_u32 length,
                           const vc_u8 public_key[32],
                           vc_u32 *signed_length);

/* Read the release fields and the package for family from the signed bytes.
 * Refuses another schema or app, an unparsable version, a missing family, a
 * file name that is not one plain name, a size of zero, and a SHA-256 that
 * is not 64 hex digits. */
vc_u16 vc_release_read(const char *text, vc_u32 signed_length,
                         const char *app, const char *family,
                         struct vc_release_info *info);

/* 64 hex digits, either case, to 32 bytes. */
vc_u16 vc_release_hex_digest(const char *hex, vc_u8 digest[32]);

#endif
