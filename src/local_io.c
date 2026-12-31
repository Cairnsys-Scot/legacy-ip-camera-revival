/* W90N745 uClinux, 32-bit little-endian Linux OABI. */
#include "local_io.h"
#include <string.h>

struct poll_entry
{
    int fd;
    short events;
    short returned;
};

extern int cs_close(int);
extern int cs_ioctl(int, int, void *);
extern int cs_fcntl(int, int, int);
extern int cs_socketcall(int, const unsigned *);
extern int cs_poll(struct poll_entry *, unsigned, int);

enum
{
    NET_SOCKET = 1,
    NET_CONNECT = 3,
    NET_SEND = 9,
    NET_RECV = 10,
    NET_SETSOCKOPT = 14,
    NET_GETSOCKOPT = 15,
    READABLE = 1,
    WRITABLE = 4,
    MSG_NOSIGNAL = 0x4000,
    SETFL = 4,
    NONBLOCK = 04000,
    IFADDR = 0x8915
};

#ifdef CNM_CLIP
uint32_t clip_wall_ms(void)
#else
uint32_t local_ms(void)
#endif
{
    uint32_t tv[2];
    if (cs_gettimeofday(tv, 0))
    {
        return 0;
    }
    return tv[0] * 1000u + (uint32_t)(((uint64_t)tv[1] * 4294968u) >> 32);
}

static int ready(int fd, short events, int timeout)
{
    struct poll_entry p = {fd, events, 0};
    int n = cs_poll(&p, 1, timeout);
    if (n <= 0)
    {
        return n;
    }
    return p.returned == events ? 1 : -1;
}

static int open_local(void *context, enum channel ch)
{
    struct local_io *io = context;
    if (!io->port || io->port > 65535 || io->fd[ch] != -1)
    {
        return -1;
    }
    int fd = cs_socketcall(NET_SOCKET, (unsigned[]){2, 1, 0});
    if (fd < 0)
    {
        return fd;
    }
    io->fd[ch] = fd;
    unsigned char addr[16] = {2, 0, io->port >> 8, io->port, 127, 0, 0, 1};
    if (io->use_eth0)
    {
        /* SIOCGIFADDR returns the kernel's own interface address. */
        unsigned char req[40] = "eth0";
        if (cs_ioctl(fd, IFADDR, req) || req[16] != 2 || !req[20] || req[20] >= 224)
        {
            return -2;
        }
        memcpy(addr + 4, req + 20, 4);
    }
    if (cs_fcntl(fd, SETFL, NONBLOCK))
    {
        return -3;
    }
    int one = 1;
    if (cs_socketcall(NET_SETSOCKOPT, (unsigned[]){fd, 6, 1, (unsigned)&one, 4}))
    {
        return -4;
    }
    int result = cs_socketcall(NET_CONNECT, (unsigned[]){fd, (unsigned)addr, sizeof(addr)});
    if (result == -115) /* EINPROGRESS */
    {
        int error = -1;
        unsigned size = sizeof(error);
        if (ready(fd, WRITABLE, 500) != 1 ||
            cs_socketcall(NET_GETSOCKOPT, (unsigned[]){fd, 1, 4, (unsigned)&error, (unsigned)&size}))
        {
            return -5;
        }
        result = -error;
    }
    return result;
}

static int transfer(int fd, int op, unsigned ptr, unsigned remaining)
{
    uint32_t start = local_ms();
    for (unsigned tries = 0; tries < 64 && remaining; ++tries)
    {
        uint32_t elapsed = local_ms() - start;
        if (elapsed >= 300 || ready(fd, op == NET_SEND ? WRITABLE : READABLE, 300 - elapsed) != 1)
        {
            return -1;
        }
        unsigned flags = op == NET_SEND ? MSG_NOSIGNAL : 0;
        int n = cs_socketcall(op, (unsigned[]){fd, ptr, remaining, flags});
        if (n <= 0 || (unsigned)n > remaining)
        {
            return -1;
        }
        remaining -= n;
        ptr += n;
    }
    return remaining ? -1 : 0;
}

static int send_exact(void *context, enum channel ch, const uint8_t *data, unsigned size)
{
    struct local_io *io = context;
    return transfer(io->fd[ch], NET_SEND, (unsigned)data, size);
}

static int read_exact(void *context, enum channel ch, uint8_t *data, unsigned size)
{
    struct local_io *io = context;
    return transfer(io->fd[ch], NET_RECV, (unsigned)data, size);
}

static int poll_control(void *context)
{
    struct local_io *io = context;
    int fd = io->fd[CONTROL];
    int state = ready(fd, READABLE, 0);
    if (state == 1)
    {
        /* Drain asynchronous notifications without blocking the media stream. */
        uint8_t discard[256];
        return cs_socketcall(NET_RECV, (unsigned[]){fd, (unsigned)discard, sizeof(discard), 0}) <= 0;
    }
    return state;
}

static void close_all(void *context)
{
    struct local_io *io = context;
    for (unsigned ch = 0; ch < 2; ++ch)
    {
        if (io->fd[ch] >= 0)
        {
            cs_close(io->fd[ch]);
            io->fd[ch] = -1;
        }
    }
}

void local_init(struct local_io *io, unsigned port, int use_eth0)
{
    io->fd[CONTROL] = io->fd[MEDIA] = -1;
    io->port = port;
    io->use_eth0 = use_eth0;
    io->api.context = io;
    io->api.open_local = open_local;
    io->api.send_exact = send_exact;
    io->api.read_exact = read_exact;
    io->api.poll_control = poll_control;
    io->api.close_all = close_all;
}
