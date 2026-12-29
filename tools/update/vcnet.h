/* VCUPDATE.EXE's HTTP client: one request to one server. */
#ifndef VCNET_H
#define VCNET_H

#define VC_NET_OK 0
#define VC_NET_NO_NETWORK 1 /* the server was not reached */
#define VC_NET_FAILED 2     /* it was, and then something went wrong */
#define VC_NET_REFUSED 3    /* the receiver wanted no more */

/* Takes the answer in pieces. FALSE stops it. */
typedef BOOL (*vc_net_sink)(void *context, const BYTE *data, DWORD length);

/* Windows' own HTTP first, because it knows the proxy set in Internet Explorer.
 * Without it, or if it does not reach the server, plain Winsock. */
int vc_net_get(const char *host, WORD port, const char *path, vc_net_sink sink, void *context,
               DWORD *status);

struct vc_net_body {
    const BYTE *bytes;
    DWORD length;
};

/* Sends the body. It is never sent a second time after it may have arrived: then this
 * gives VC_NET_FAILED. */
int vc_net_post(const char *host, WORD port, const char *path, const struct vc_net_body *body,
                vc_net_sink sink, void *context, DWORD *status);

#ifdef VC_TEST_UPDATES
extern int vc_net_winsock_only;
#endif

#endif
