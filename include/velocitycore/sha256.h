/*
 * SHA-256, as specified by FIPS 180-4 section 6.2.
 *
 * The updater (VCUPDATE.EXE) hashes every downloaded zip with this and compares
 * the digest against the signed release file, so the module is the second
 * link in the chain whose first is include\velocitycore\ed25519.h.
 *
 * Pure computation: no I/O, no OS, and no C library call - the module is
 * linked into runtime-free Win32 tools (-zl, no default libraries), so even
 * memcpy is a loop here. Streaming, so a file can be fed in whatever pieces
 * it is read in; the total length is counted in 64 bits as two 32-bit
 * halves because no 64-bit type is available to this tree.
 */
#ifndef VELOCITYCORE_SHA256_H
#define VELOCITYCORE_SHA256_H

#include "velocitycore/signed.h"

#define VC_SHA256_DIGEST_BYTES ((vc_u16)32u)
#define VC_SHA256_BLOCK_BYTES  ((vc_u16)64u)

/*
 * The running state.
 *
 * buffer holds the bytes of a block that is not yet complete; buffered is
 * how many. count_hi:count_lo is the number of message bytes absorbed so
 * far, which FIPS 180-4 5.1.1 needs (as a bit count) in the final padding.
 */
struct vc_sha256 {
    vc_u32 state[8];
    vc_u32 count_lo;
    vc_u32 count_hi;
    vc_u16 buffered;
    vc_u8 buffer[64];
};

/* Start a new hash with the FIPS 180-4 5.3.3 initial value. */
void vc_sha256_init(struct vc_sha256 *ctx);

/* Absorb length bytes. Any number of calls of any size, including zero. */
void vc_sha256_update(struct vc_sha256 *ctx,
                       const void *data,
                       vc_u32 length);

/* Pad, finish, and write the 32-byte digest. The context is spent; call
 * vc_sha256_init again before reusing it. */
void vc_sha256_final(struct vc_sha256 *ctx, vc_u8 digest[32]);

/* The digest as 64 lowercase hex characters and a terminating NUL - the form
 * the release file carries. */
void vc_sha256_hex(const vc_u8 digest[32], char out[65]);

#endif /* VELOCITYCORE_SHA256_H */
