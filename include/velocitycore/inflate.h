/*
 * A raw Deflate decoder (RFC 1951), for the updater's release zips.
 *
 * The updater, VCUPDATE.EXE, holds a downloaded release zip in one buffer and
 * extracts named files from it. The zips are written by Compress-Archive, so
 * nearly every member is a Deflate stream.
 * This is the half of that work that turns one such stream into bytes.
 *
 * It is pure: no I/O, no allocation, no C runtime, no static mutable state -
 * the modules in src\common are linked into runtime-free Win32 tools. It is
 * written for robustness rather than speed. Every input read is checked
 * against input_length and every output write against output_capacity; a
 * malformed stream ends in a status code, never in a read or write outside
 * the two buffers, and never in a loop that consumes no input. Speed is not a
 * goal: one release zip is a few hundred kilobytes, decoded once.
 *
 * Only the raw format is accepted. There is no zlib (RFC 1950) or gzip
 * (RFC 1952) wrapper to strip; zip method 8 stores the raw stream.
 */
#ifndef VELOCITYCORE_INFLATE_H
#define VELOCITYCORE_INFLATE_H

#include "velocitycore/signed.h"

/*
 * Why decoding stopped. Distinct codes rather than a boolean because a field
 * report of a failed update needs to say whether the download was cut short
 * (TRUNCATED) or the bytes themselves are wrong (everything else).
 */
#define VC_INFLATE_OK           ((vc_u16)0u)
#define VC_INFLATE_TRUNCATED    ((vc_u16)1u)  /* input ended inside the stream */
#define VC_INFLATE_BAD_BLOCK    ((vc_u16)2u)  /* BTYPE 11, or HLIT/HCLEN out of range */
#define VC_INFLATE_BAD_STORED   ((vc_u16)3u)  /* stored block LEN != ~NLEN */
#define VC_INFLATE_BAD_LENGTHS  ((vc_u16)4u)  /* code length set over-subscribed, incomplete or malformed */
#define VC_INFLATE_BAD_CODE     ((vc_u16)5u)  /* bit pattern not in the code, or symbol 286/287 */
#define VC_INFLATE_BAD_DISTANCE ((vc_u16)6u)  /* distance symbol 30/31, or before start of output */
#define VC_INFLATE_OUTPUT_FULL  ((vc_u16)7u)  /* stream decodes to more than output_capacity */
#define VC_INFLATE_BAD_ARGUMENT ((vc_u16)8u)  /* null pointer passed */

/*
 * Code sizes from RFC 1951 3.2.5-3.2.7. 288 literal/length symbols because
 * the fixed code assigns lengths to 286 and 287 (they complete the code) even
 * though neither may appear in data; 32 distance symbols for the same reason
 * with 30 and 31. 19 is the code length alphabet. 15 is the longest code.
 */
#define VC_INFLATE_MAX_BITS        ((vc_u16)15u)
#define VC_INFLATE_LITLEN_SYMBOLS  ((vc_u16)288u)
#define VC_INFLATE_DIST_SYMBOLS    ((vc_u16)32u)
#define VC_INFLATE_CLEN_SYMBOLS    ((vc_u16)19u)

/*
 * One canonical Huffman code, as RFC 1951 3.2.2 defines it: how many codes
 * there are of each length, and the symbols in code order. That pair is the
 * whole code - the codes themselves follow from the counts - so nothing
 * larger needs building, and decoding walks the lengths shortest first.
 */
struct vc_inflate_code {
    vc_u16 count[VC_INFLATE_MAX_BITS + 1];
    vc_u16 symbol[VC_INFLATE_LITLEN_SYMBOLS];
};

/*
 * The whole decoder state: about 1.5 KB. It is public so a caller with a
 * small stack can supply it from elsewhere; vc_inflate() simply puts one on
 * its own stack. Callers do not initialise or read it.
 */
struct vc_inflate_state {
    const vc_u8 *input;
    vc_u32 input_length;
    vc_u32 input_position;
    vc_u32 bit_buffer;
    vc_u16 bit_count;

    vc_u8 *output;
    vc_u32 output_capacity;
    vc_u32 output_position;

    struct vc_inflate_code litlen;
    struct vc_inflate_code distance;
    /* Code lengths for one dynamic block's literal/length and distance
     * alphabets, decoded as the single sequence RFC 1951 3.2.7 describes. */
    vc_u8 lengths[VC_INFLATE_LITLEN_SYMBOLS + VC_INFLATE_DIST_SYMBOLS];
};

/*
 * Decode the raw Deflate stream input[0 .. input_length) into
 * output[0 .. output_capacity).
 *
 * *output_length is always written: on success the decoded size, on failure
 * how many bytes had been written when decoding stopped (those bytes are not
 * to be trusted). Bytes after the final block's end are ignored, as a zip
 * member may legitimately be padded.
 *
 * An empty input is TRUNCATED: the shortest valid stream is two bytes.
 */
vc_u16 vc_inflate(const vc_u8 *input,
                    vc_u32 input_length,
                    vc_u8 *output,
                    vc_u32 output_capacity,
                    vc_u32 *output_length);

/* The same, with the decoder state supplied by the caller. */
vc_u16 vc_inflate_with_state(struct vc_inflate_state *state,
                               const vc_u8 *input,
                               vc_u32 input_length,
                               vc_u8 *output,
                               vc_u32 output_capacity,
                               vc_u32 *output_length);

#endif /* VELOCITYCORE_INFLATE_H */
