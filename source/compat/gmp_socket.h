#ifndef GMP_COMPAT_SOCKET_H
#define GMP_COMPAT_SOCKET_H
/* PSL1GHT's sockets aren't file descriptors: they have their own close, and non-blocking is a socket option. */
#include <stdbool.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <poll.h>

int closesocket(int fd); /* in libnet, not in its headers */

#ifndef SO_NBIO
#define SO_NBIO 0x1100
#endif
static inline int sock_nonblock(int s, bool on)
{
    int v = on;
    return setsockopt(s, SOL_SOCKET, SO_NBIO, &v, sizeof(v));
}
#endif
