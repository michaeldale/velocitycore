/*
 * CRC-32 as zip uses it (PKWARE APPNOTE.TXT 4.4.7): the IEEE 802.3
 * polynomial 0x04C11DB7, bit-reflected (0xEDB88320), register preset to all
 * ones and the result complemented. The check value of the nine ASCII bytes
 * "123456789" is 0xCBF43926.
 *
 * Incremental use: crc = VC_CRC32_INITIAL; crc = vc_crc32_update(crc, ...)
 * as often as needed; vc_crc32_final(crc) is the value a zip header holds.
 */
#ifndef VELOCITYCORE_CRC32_H
#define VELOCITYCORE_CRC32_H

#include "velocitycore/signed.h"

#define VC_CRC32_INITIAL ((vc_u32)0xFFFFFFFFul)

vc_u32 vc_crc32_update(vc_u32 crc, const vc_u8 *data, vc_u32 length);
vc_u32 vc_crc32_final(vc_u32 crc);

/* The whole computation over one buffer. */
vc_u32 vc_crc32(const vc_u8 *data, vc_u32 length);

#endif /* VELOCITYCORE_CRC32_H */
