#ifndef GMU_COMPAT_NETWORK_H
#define GMU_COMPAT_NETWORK_H

/* libogc's net_* socket calls (which return -errno) on PSL1GHT's sockets. The network
 * itself is brought up by ftp_net_start() (ftp.c). */

#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <gmp_socket.h>
#ifndef TCP_NODELAY
#define TCP_NODELAY 1
#endif

#include "ftp.h"

static inline int gmu_net_ret(int r)
{
    return r < 0 ? -(errno ? errno : EIO) : r;
}

#define net_socket(d, t, p)           gmu_net_ret(socket(d, t, p))
#define net_bind(s, a, l)             gmu_net_ret(bind(s, a, l))
#define net_listen(s, b)              gmu_net_ret(listen(s, b))
#define net_accept(s, a, l)           gmu_net_ret(accept(s, a, (socklen_t *)(l)))
#define net_connect(s, a, l)          gmu_net_ret(connect(s, a, l))
#define net_recv(s, b, l, f)          gmu_net_ret(recv(s, b, l, f))
#define net_send(s, b, l, f)          gmu_net_ret(send(s, b, l, f))
#define net_close(s)                  closesocket(s)
#define net_shutdown(s, h)            shutdown(s, h)
#define net_setsockopt(s, l, o, v, n) gmu_net_ret(setsockopt(s, l, o, v, n))
#define net_poll(p, n, t)             gmu_net_ret(poll(p, n, t))
#define pollsd                        pollfd

/* libogc passes IOS's non-blocking flag (4) to net_fcntl */
static inline int net_fcntl(int s, int cmd, int flags)
{
    return cmd == F_SETFL ? gmu_net_ret(sock_nonblock(s, (flags & 4) != 0)) : 0;
}

static inline unsigned net_gethostip(void)
{
    return ftp_host_ip();
}

#endif
