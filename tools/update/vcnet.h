/* VCUPDATE.EXE's HTTP client: fetches one file from one server. */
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

#ifdef VC_TEST_UPDATES
extern int vc_net_winsock_only;
#endif

#endif
