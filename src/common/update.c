/*
 * The update server's protocol: the pure half. See update.h. No C library.
 */
#include "velocitycore/update.h"

static char vc_update_lower(char value)
{
    if (value >= 'A' && value <= 'Z') {
        return (char)(value - 'A' + 'a');
    }
    return value;
}

static vc_u16 vc_update_is_space(char value)
{
    if (value == ' ' || value == '\t' || value == '\r') {
        return VC_TRUE;
    }
    return VC_FALSE;
}

static vc_u16 vc_update_is_digit(char value)
{
    if (value >= '0' && value <= '9') {
        return VC_TRUE;
    }
    return VC_FALSE;
}

/* Equal without case over exactly length bytes of left, and right ends
 * there too. */
static vc_u16 vc_update_span_equals(const char *left, vc_u32 length,
                                      const char *right)
{
    vc_u32 index;

    for (index = 0u; index < length; ++index) {
        if (right[index] == '\0') {
            return VC_FALSE;
        }
        if (vc_update_lower(left[index]) != vc_update_lower(right[index])) {
            return VC_FALSE;
        }
    }
    if (right[length] != '\0') {
        return VC_FALSE;
    }
    return VC_TRUE;
}

vc_u16 vc_update_url_encode(const char *text, char *output,
                              vc_u32 capacity)
{
    static const char hex[] = "0123456789ABCDEF";
    vc_u32 used = 0u;
    vc_u8 value;

    if (capacity == 0u) {
        return VC_FALSE;
    }
    output[0] = '\0';
    for (; *text != '\0'; ++text) {
        value = (vc_u8)*text;
        /* RFC 3986 2.3 unreserved: ALPHA / DIGIT / "-" / "." / "_" / "~". */
        if ((value >= 'A' && value <= 'Z') || (value >= 'a' && value <= 'z') ||
            (value >= '0' && value <= '9') || value == '-' || value == '.' ||
            value == '_' || value == '~') {
            if (used + 1u >= capacity) {
                output[0] = '\0';
                return VC_FALSE;
            }
            output[used++] = (char)value;
            continue;
        }
        if (used + 3u >= capacity) {
            output[0] = '\0';
            return VC_FALSE;
        }
        output[used++] = '%';
        output[used++] = hex[value >> 4];
        output[used++] = hex[value & 0x0Fu];
    }
    output[used] = '\0';
    return VC_TRUE;
}

vc_u16 vc_update_ini_value(const char *text, vc_u32 length,
                             const char *section, const char *key,
                             char *output, vc_u32 capacity)
{
    vc_u32 position = 0u;
    vc_u16 in_section = VC_FALSE;

    if (capacity == 0u) {
        return VC_FALSE;
    }
    output[0] = '\0';
    while (position < length) {
        vc_u32 start = position;
        vc_u32 end;
        vc_u32 equals;

        while (position < length && text[position] != '\n') {
            ++position;
        }
        end = position;
        if (position < length) {
            ++position;
        }
        while (start < end && vc_update_is_space(text[start])) {
            ++start;
        }
        while (end > start && vc_update_is_space(text[end - 1u])) {
            --end;
        }
        if (start == end) {
            continue;
        }

        if (text[start] == '[') {
            in_section = VC_FALSE;
            if (text[end - 1u] == ']' &&
                vc_update_span_equals(text + start + 1u,
                                       end - start - 2u, section)) {
                in_section = VC_TRUE;
            }
            continue;
        }
        if (!in_section) {
            continue;
        }

        for (equals = start; equals < end && text[equals] != '='; ++equals) {
        }
        if (equals == end) {
            continue;
        }
        {
            vc_u32 key_end = equals;
            vc_u32 value_start = equals + 1u;
            vc_u32 index;

            while (key_end > start && vc_update_is_space(text[key_end - 1u])) {
                --key_end;
            }
            if (!vc_update_span_equals(text + start, key_end - start, key)) {
                continue;
            }
            while (value_start < end &&
                   vc_update_is_space(text[value_start])) {
                ++value_start;
            }
            if (end - value_start + 1u > capacity) {
                return VC_FALSE;
            }
            for (index = 0u; index < end - value_start; ++index) {
                output[index] = text[value_start + index];
            }
            output[index] = '\0';
            return VC_TRUE;
        }
    }
    return VC_FALSE;
}

vc_u16 vc_update_url_split(const char *url, struct vc_update_url *url_out)
{
    static const char scheme[] = "http://";
    vc_u32 index;
    vc_u32 host_length = 0u;
    vc_u32 path_length = 0u;
    vc_u32 port = VC_UPDATE_PORT;

    for (index = 0u; scheme[index] != '\0'; ++index) {
        if (vc_update_lower(url[index]) != scheme[index]) {
            return VC_FALSE;
        }
    }
    url += index;

    while (*url != '\0' && *url != ':' && *url != '/') {
        char value = *url;

        if (!((value >= 'A' && value <= 'Z') || (value >= 'a' && value <= 'z') ||
              vc_update_is_digit(value) || value == '.' || value == '-')) {
            return VC_FALSE;
        }
        if (host_length + 1u >= VC_UPDATE_HOST_MAX) {
            return VC_FALSE;
        }
        url_out->host[host_length++] = value;
        ++url;
    }
    if (host_length == 0u) {
        return VC_FALSE;
    }
    url_out->host[host_length] = '\0';

    if (*url == ':') {
        vc_u32 digits = 0u;

        ++url;
        port = 0u;
        while (vc_update_is_digit(*url)) {
            port = port * 10u + (vc_u32)(*url - '0');
            if (++digits > 5u || port > 65535u) {
                return VC_FALSE;
            }
            ++url;
        }
        if (digits == 0u || port == 0u) {
            return VC_FALSE;
        }
    }
    url_out->port = (vc_u16)port;

    if (*url == '\0') {
        url_out->path[0] = '/';
        url_out->path[1] = '\0';
        return VC_TRUE;
    }
    if (*url != '/') {
        return VC_FALSE;
    }
    while (*url != '\0') {
        /* Printable, non-space ASCII only: the path goes into a request
         * line verbatim, where a space or CR would end it early. */
        if ((vc_u8)*url <= 0x20u || (vc_u8)*url >= 0x7Fu) {
            return VC_FALSE;
        }
        if (path_length + 1u >= VC_UPDATE_PATH_MAX) {
            return VC_FALSE;
        }
        url_out->path[path_length++] = *url;
        ++url;
    }
    url_out->path[path_length] = '\0';
    return VC_TRUE;
}

vc_u16 vc_update_http_head(const char *raw, vc_u32 length,
                             vc_u32 *status, vc_u32 *body_offset,
                             vc_u32 *content_length)
{
    static const char version[] = "http/1.";
    static const char length_name[] = "content-length";
    vc_u32 index;
    vc_u32 head_end = 0u;
    vc_u32 position;
    vc_u32 code = 0u;

    /* The head ends at the first empty line; accept bare LF as well as
     * CRLF, as RFC 7230 3.5 recommends a recipient does. */
    for (index = 0u; index < length; ++index) {
        if (raw[index] != '\n') {
            continue;
        }
        if (index + 1u < length && raw[index + 1u] == '\n') {
            head_end = index + 2u;
            break;
        }
        if (index + 2u < length && raw[index + 1u] == '\r' &&
            raw[index + 2u] == '\n') {
            head_end = index + 3u;
            break;
        }
    }
    /* "HTTP/1.x NNN" and its line end at least, so the reads below stay
     * inside the head. */
    if (head_end < 14u) {
        return VC_FALSE;
    }

    for (index = 0u; version[index] != '\0'; ++index) {
        if (vc_update_lower(raw[index]) != version[index]) {
            return VC_FALSE;
        }
    }
    /* "HTTP/1.x NNN": the minor digit, one space, three digits. */
    if (!vc_update_is_digit(raw[index]) || raw[index + 1u] != ' ') {
        return VC_FALSE;
    }
    for (position = index + 2u; position < index + 5u; ++position) {
        if (!vc_update_is_digit(raw[position])) {
            return VC_FALSE;
        }
        code = code * 10u + (vc_u32)(raw[position] - '0');
    }
    *status = code;
    *body_offset = head_end;
    *content_length = VC_UPDATE_NO_LENGTH;

    position = 0u;
    while (position < head_end) {
        vc_u32 start = position;
        vc_u32 name_length = 0u;

        while (position < head_end && raw[position] != '\n') {
            ++position;
        }
        ++position;
        while (start + name_length < position &&
               raw[start + name_length] != ':') {
            ++name_length;
        }
        if (start + name_length >= position ||
            name_length != sizeof(length_name) - 1u) {
            continue;
        }
        for (index = 0u; index < name_length; ++index) {
            if (vc_update_lower(raw[start + index]) != length_name[index]) {
                break;
            }
        }
        if (index != name_length) {
            continue;
        }
        index = start + name_length + 1u;
        while (index < position && raw[index] == ' ') {
            ++index;
        }
        if (index >= position || !vc_update_is_digit(raw[index])) {
            return VC_FALSE;
        }
        {
            vc_u32 value = 0u;

            while (index < position && vc_update_is_digit(raw[index])) {
                /* 0x19999999 * 10 + 9 is the last value that fits. */
                if (value > 0x19999998ul) {
                    return VC_FALSE;
                }
                value = value * 10u + (vc_u32)(raw[index] - '0');
                ++index;
            }
            *content_length = value;
        }
    }
    return VC_TRUE;
}

vc_u16 vc_update_report_code_valid(const char *code)
{
    static const char start[] = "V9X-";
    vc_u32 index;

    for (index = 0u; index < 10u; ++index) {
        char value = code[index];

        if (index < 4u ? value != start[index]
                       : !(vc_update_is_digit(value) || (value >= 'A' && value <= 'Z')) ||
                             value == 'I' || value == 'L' || value == 'O' || value == 'U') {
            return VC_FALSE;
        }
    }
    return code[10] == '\0' ? VC_TRUE : VC_FALSE;
}

vc_u16 vc_update_version_parse(const char *text, vc_u32 *major,
                                 vc_u32 *minor, vc_u32 *patch)
{
    vc_u32 parts[3];
    vc_u32 count = 0u;

    if (*text == 'v' || *text == 'V') {
        ++text;
    }
    for (;;) {
        vc_u32 value = 0u;
        vc_u32 digits = 0u;

        while (vc_update_is_digit(*text)) {
            value = value * 10u + (vc_u32)(*text - '0');
            if (++digits > 5u || value > 65535u) {
                return VC_FALSE;
            }
            ++text;
        }
        if (digits == 0u) {
            return VC_FALSE;
        }
        parts[count++] = value;
        if (*text == '\0') {
            break;
        }
        if (*text != '.' || count == 3u) {
            return VC_FALSE;
        }
        ++text;
    }
    if (count < 2u) {
        return VC_FALSE;
    }
    *major = parts[0];
    *minor = parts[1];
    *patch = (count == 3u) ? parts[2] : 0u;
    return VC_TRUE;
}

vc_s32 vc_update_version_compare(const char *left, const char *right)
{
    vc_u32 left_parts[3];
    vc_u32 right_parts[3];
    vc_u32 index;

    if (!vc_update_version_parse(left, &left_parts[0], &left_parts[1],
                                  &left_parts[2]) ||
        !vc_update_version_parse(right, &right_parts[0], &right_parts[1],
                                  &right_parts[2])) {
        return -2;
    }
    for (index = 0u; index < 3u; ++index) {
        if (left_parts[index] < right_parts[index]) {
            return -1;
        }
        if (left_parts[index] > right_parts[index]) {
            return 1;
        }
    }
    return 0;
}
