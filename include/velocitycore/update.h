/*
 * The update server's protocol: the pure half, so that the host tests can hold it to a
 * table. URL encoding, the INI-shaped replies, URLs, the head of an HTTP response and
 * version order. VCUPDATE.EXE does the talking (tools\update).
 *
 * The replies are read with this parser and not GetPrivateProfileString: the signed
 * release file must be read only up to its signature.
 */
#ifndef VELOCITYCORE_UPDATE_H
#define VELOCITYCORE_UPDATE_H

#include "velocitycore/signed.h"

#define VC_UPDATE_HOST "michaeldale.com.au"
#define VC_UPDATE_PORT 80u
#define VC_UPDATE_CHECK_PATH "/v9update/check"
#define VC_UPDATE_REPORT_PATH "/v9update/report"
#define VC_UPDATE_APP "velocitycore"
/* The server names a package <app>-<version>-<family>.zip. There is only one. */
#define VC_UPDATE_FAMILY "win32"

/* Longest host and path a reply may hand back. Longer is refused, not
 * truncated: a truncated path fetches something else. */
#define VC_UPDATE_HOST_MAX 64u
#define VC_UPDATE_PATH_MAX 256u

struct vc_update_url {
    char host[VC_UPDATE_HOST_MAX];
    vc_u16 port;
    char path[VC_UPDATE_PATH_MAX];
};

/* Percent-encode text for a query-string value (RFC 3986 unreserved
 * characters pass, everything else becomes %XX). VC_FALSE, with output
 * empty, if it does not fit. */
vc_u16 vc_update_url_encode(const char *text, char *output,
                              vc_u32 capacity);

/* The value of key in [section] of an INI-shaped text of the given length.
 * Section and key compare without case; the first match wins; CR, and
 * spaces around the key and value, are trimmed. VC_FALSE when absent or
 * when the value does not fit capacity (refused rather than truncated). */
vc_u16 vc_update_ini_value(const char *text, vc_u32 length,
                             const char *section, const char *key,
                             char *output, vc_u32 capacity);

/* Split an absolute http:// URL. Only http, a host of letters, digits, dot
 * and hyphen, an optional port, and a path of printable non-space ASCII. */
vc_u16 vc_update_url_split(const char *url, struct vc_update_url *url_out);

/* No Content-Length header in a response. */
#define VC_UPDATE_NO_LENGTH 0xFFFFFFFFul

/* Parse the head of a raw HTTP/1.x response: the status code, where the
 * body starts, and Content-Length if present. VC_FALSE until the blank
 * line ending the head is in the buffer, or if the status line is not
 * HTTP. */
vc_u16 vc_update_http_head(const char *raw, vc_u32 length,
                             vc_u32 *status, vc_u32 *body_offset,
                             vc_u32 *content_length);

/* A report code as the server gives them: V9X- and six of the digits and capital letters
 * without I, L, O and U. */
vc_u16 vc_update_report_code_valid(const char *code);

/* A version: an optional leading v, then two or three dot-separated
 * decimal numbers, each below 65536. The patch is 0 when absent. */
vc_u16 vc_update_version_parse(const char *text, vc_u32 *major,
                                 vc_u32 *minor, vc_u32 *patch);

/* -1, 0 or 1 as left is older than, equal to or newer than right,
 * numerically. Unparsable versions compare as -2, which every caller must
 * treat as "refuse". */
vc_s32 vc_update_version_compare(const char *left, const char *right);

#endif
