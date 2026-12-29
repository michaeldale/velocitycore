/*
 * VCUPDATE.EXE's HTTP client. See vcnet.h. Both libraries are loaded by hand, so the
 * program also starts on a computer that has neither.
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <wininet.h>
#include <winsock.h>
#include <stdio.h>
#include <string.h>

#include "velocitycore/build.h"
#include "velocitycore/update.h"
#include "vcnet.h"

#define AGENT "VCUPDATE/" VC_VERSION_STRING " (Win9x)"
#define TIMEOUT_MS 30000ul
#define CHUNK 4096
#define HEAD_MAX 4096 /* the server sends a few short headers */

/* The server never redirects these addresses, so a redirect is somebody else's. */
#define WININET_FLAGS (INTERNET_FLAG_RELOAD | INTERNET_FLAG_NO_CACHE_WRITE | \
                       INTERNET_FLAG_NO_COOKIES | INTERNET_FLAG_NO_UI | \
                       INTERNET_FLAG_PRAGMA_NOCACHE | INTERNET_FLAG_NO_AUTO_REDIRECT)

typedef HINTERNET (WINAPI *open_fn)(LPCSTR, DWORD, LPCSTR, LPCSTR, DWORD);
typedef HINTERNET (WINAPI *connect_fn)(HINTERNET, LPCSTR, INTERNET_PORT, LPCSTR, LPCSTR, DWORD,
                                       DWORD, DWORD);
typedef HINTERNET (WINAPI *request_fn)(HINTERNET, LPCSTR, LPCSTR, LPCSTR, LPCSTR, LPCSTR *,
                                       DWORD, DWORD);
typedef BOOL (WINAPI *send_request_fn)(HINTERNET, LPCSTR, DWORD, LPVOID, DWORD);
typedef BOOL (WINAPI *query_fn)(HINTERNET, DWORD, LPVOID, LPDWORD, LPDWORD);
typedef BOOL (WINAPI *read_fn)(HINTERNET, LPVOID, DWORD, LPDWORD);
typedef BOOL (WINAPI *close_fn)(HINTERNET);
typedef BOOL (WINAPI *option_fn)(HINTERNET, DWORD, LPVOID, DWORD);

typedef int (PASCAL *startup_fn)(WORD, LPWSADATA);
typedef int (PASCAL *last_error_fn)(void);
typedef struct hostent *(PASCAL *by_name_fn)(const char *);
typedef SOCKET (PASCAL *socket_fn)(int, int, int);
typedef int (PASCAL *sock_connect_fn)(SOCKET, const struct sockaddr *, int);
typedef int (PASCAL *sock_send_fn)(SOCKET, const char *, int, int);
typedef int (PASCAL *sock_recv_fn)(SOCKET, char *, int, int);
typedef int (PASCAL *sock_close_fn)(SOCKET);
typedef int (PASCAL *select_fn)(int, fd_set *, fd_set *, fd_set *, const struct timeval *);
typedef int (PASCAL *ioctl_fn)(SOCKET, long, u_long *);

#ifdef VC_TEST_UPDATES
int vc_net_winsock_only;
#endif

/* *reached: the request went out, so its failure is final. */
static int get_by_wininet(const char *host, WORD port, const char *path, vc_net_sink sink,
                          void *context, DWORD *status, BOOL *reached)
{
    HMODULE library = LoadLibrary("WININET.DLL");
    open_fn open;
    connect_fn connect_to;
    request_fn request;
    send_request_fn send_request;
    query_fn query;
    read_fn read;
    close_fn close;
    option_fn option;
    HINTERNET session;
    HINTERNET connection = NULL;
    HINTERNET handle = NULL;
    BYTE chunk[CHUNK];
    DWORD value = TIMEOUT_MS;
    DWORD bytes;
    DWORD length = VC_UPDATE_NO_LENGTH;
    DWORD received = 0;
    int result = VC_NET_NO_NETWORK;

    *reached = FALSE;
    if (!library) {
        return VC_NET_NO_NETWORK;
    }
    open = (open_fn)GetProcAddress(library, "InternetOpenA");
    connect_to = (connect_fn)GetProcAddress(library, "InternetConnectA");
    request = (request_fn)GetProcAddress(library, "HttpOpenRequestA");
    send_request = (send_request_fn)GetProcAddress(library, "HttpSendRequestA");
    query = (query_fn)GetProcAddress(library, "HttpQueryInfoA");
    read = (read_fn)GetProcAddress(library, "InternetReadFile");
    close = (close_fn)GetProcAddress(library, "InternetCloseHandle");
    option = (option_fn)GetProcAddress(library, "InternetSetOptionA");
    if (!open || !connect_to || !request || !send_request || !query || !read || !close) {
        return VC_NET_NO_NETWORK;
    }
    session = open(AGENT, INTERNET_OPEN_TYPE_PRECONFIG, NULL, NULL, 0);
    if (!session) {
        return VC_NET_NO_NETWORK;
    }
    if (option) {
        option(session, INTERNET_OPTION_CONNECT_TIMEOUT, &value, sizeof value);
        option(session, INTERNET_OPTION_SEND_TIMEOUT, &value, sizeof value);
        option(session, INTERNET_OPTION_RECEIVE_TIMEOUT, &value, sizeof value);
    }
    connection = connect_to(session, host, port, NULL, NULL, INTERNET_SERVICE_HTTP, 0, 0);
    handle = connection ? request(connection, "GET", path, "HTTP/1.0", NULL, NULL,
                                  WININET_FLAGS, 0) : NULL;
    if (!handle || !send_request(handle, NULL, 0, NULL, 0)) {
        goto done;
    }
    *reached = TRUE;
    result = VC_NET_FAILED;
    bytes = sizeof value;
    if (!query(handle, HTTP_QUERY_STATUS_CODE | HTTP_QUERY_FLAG_NUMBER, &value, &bytes, NULL)) {
        goto done;
    }
    *status = value;
    bytes = sizeof value;
    if (query(handle, HTTP_QUERY_CONTENT_LENGTH | HTTP_QUERY_FLAG_NUMBER, &value, &bytes, NULL)) {
        length = value;
    }
    for (;;) {
        if (!read(handle, chunk, sizeof chunk, &bytes)) {
            goto done;
        }
        if (!bytes) {
            break;
        }
        if (!sink(context, chunk, bytes)) {
            result = VC_NET_REFUSED;
            goto done;
        }
        received += bytes;
    }
    if (length == VC_UPDATE_NO_LENGTH || received == length) { /* else it was cut short */
        result = VC_NET_OK;
    }
done:
    if (handle) {
        close(handle);
    }
    if (connection) {
        close(connection);
    }
    close(session);
    return result;
}

/* Waits until the socket can be written to or read from. */
static BOOL wait_for(select_fn select_on, SOCKET s, BOOL write)
{
    fd_set set;
    fd_set errors;
    struct timeval limit;

    FD_ZERO(&set);
    FD_SET(s, &set);
    FD_ZERO(&errors);
    FD_SET(s, &errors);
    limit.tv_sec = TIMEOUT_MS / 1000;
    limit.tv_usec = 0;
    if (write) { /* a connection that fails shows in the third set */
        return select_on(0, NULL, &set, &errors, &limit) == 1 && errors.fd_count == 0;
    }
    return select_on(0, &set, NULL, NULL, &limit) == 1;
}

static int get_by_winsock(const char *host, WORD port, const char *path, vc_net_sink sink,
                          void *context, DWORD *status)
{
    HMODULE library = LoadLibrary("WSOCK32.DLL");
    startup_fn startup;
    last_error_fn last_error;
    by_name_fn by_name;
    socket_fn make_socket;
    sock_connect_fn connect_to;
    sock_send_fn send_to;
    sock_recv_fn receive;
    sock_close_fn close;
    select_fn select_on;
    ioctl_fn ioctl;
    WSADATA data;
    struct hostent *found;
    struct sockaddr_in address;
    SOCKET s;
    u_long yes = 1;
    char text[VC_UPDATE_HOST_MAX + VC_UPDATE_PATH_MAX + 128];
    char head[HEAD_MAX];
    char chunk[CHUNK];
    DWORD head_used = 0;
    DWORD body = 0;
    DWORD length = VC_UPDATE_NO_LENGTH;
    DWORD received = 0;
    int text_length;
    int sent = 0;
    int got;
    int result = VC_NET_NO_NETWORK;

    if (!library) {
        return VC_NET_NO_NETWORK;
    }
    startup = (startup_fn)GetProcAddress(library, "WSAStartup");
    last_error = (last_error_fn)GetProcAddress(library, "WSAGetLastError");
    by_name = (by_name_fn)GetProcAddress(library, "gethostbyname");
    make_socket = (socket_fn)GetProcAddress(library, "socket");
    connect_to = (sock_connect_fn)GetProcAddress(library, "connect");
    send_to = (sock_send_fn)GetProcAddress(library, "send");
    receive = (sock_recv_fn)GetProcAddress(library, "recv");
    close = (sock_close_fn)GetProcAddress(library, "closesocket");
    select_on = (select_fn)GetProcAddress(library, "select");
    ioctl = (ioctl_fn)GetProcAddress(library, "ioctlsocket");
    /* Winsock 1.1 is what Windows 95 has. */
    if (!startup || !last_error || !by_name || !make_socket || !connect_to || !send_to ||
        !receive || !close || !select_on || !ioctl || startup(MAKEWORD(1, 1), &data) != 0) {
        return VC_NET_NO_NETWORK;
    }
    if (strlen(host) >= VC_UPDATE_HOST_MAX || strlen(path) >= VC_UPDATE_PATH_MAX) {
        return VC_NET_FAILED;
    }
    text_length = sprintf(text, "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: " AGENT "\r\n\r\n",
                          path, host);
    found = by_name(host);
    if (!found || found->h_addrtype != AF_INET || found->h_length != 4) {
        return VC_NET_NO_NETWORK;
    }
    s = make_socket(AF_INET, SOCK_STREAM, 0);
    if (s == INVALID_SOCKET) {
        return VC_NET_NO_NETWORK;
    }
    /* Does not block, so that a dead route ends in our time and not the stack's. */
    ioctl(s, FIONBIO, &yes);
    memset(&address, 0, sizeof address);
    address.sin_family = AF_INET;
    address.sin_port = (u_short)((port << 8) | (port >> 8));
    memcpy(&address.sin_addr, found->h_addr_list[0], 4);
    if ((connect_to(s, (struct sockaddr *)&address, sizeof address) != 0 &&
         last_error() != WSAEWOULDBLOCK) || !wait_for(select_on, s, TRUE)) {
        goto done;
    }
    result = VC_NET_FAILED;
    while (sent < text_length) {
        if (!wait_for(select_on, s, TRUE)) {
            goto done;
        }
        got = send_to(s, text + sent, text_length - sent, 0);
        if (got <= 0) {
            goto done;
        }
        sent += got;
    }
    for (;;) {
        char *data_at = chunk;

        if (!wait_for(select_on, s, FALSE)) {
            goto done;
        }
        if (!body) { /* the head is not complete: only what fits */
            if (head_used == sizeof head) {
                goto done;
            }
            got = receive(s, head + head_used, (int)(sizeof head - head_used), 0);
        } else {
            got = receive(s, chunk, sizeof chunk, 0);
        }
        if (got < 0) {
            goto done;
        }
        if (got == 0) {
            break;
        }
        if (!body) {
            head_used += (DWORD)got;
            if (!vc_update_http_head(head, head_used, status, &body, &length)) {
                body = 0;
                continue;
            }
            data_at = head + body;
            got = (int)(head_used - body);
        }
        if (got && !sink(context, (const BYTE *)data_at, (DWORD)got)) {
            result = VC_NET_REFUSED;
            goto done;
        }
        received += (DWORD)got;
    }
    if (body && (length == VC_UPDATE_NO_LENGTH || received == length)) {
        result = VC_NET_OK;
    }
done:
    close(s);
    return result;
}

int vc_net_get(const char *host, WORD port, const char *path, vc_net_sink sink, void *context,
               DWORD *status)
{
    BOOL reached = FALSE;
    int result = VC_NET_NO_NETWORK;

    *status = 0;
#ifdef VC_TEST_UPDATES
    if (!vc_net_winsock_only)
#endif
    result = get_by_wininet(host, port, path, sink, context, status, &reached);
    if (result != VC_NET_OK && !reached) {
        result = get_by_winsock(host, port, path, sink, context, status);
    }
    return result;
}
