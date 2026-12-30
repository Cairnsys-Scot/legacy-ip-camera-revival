/* Plain HTTP viewer only. Dedicated speaker socket, no camera control or
   filesystem API. A new camera login is required on every connection. */
#include "local_io.h"
#include "call_ws.h"
#include <string.h>

extern int cs_close(int);
extern int cs_ioctl(int, int, void *);
extern int cs_fcntl(int, int, int);
extern int cs_socketcall(int, const unsigned *);
extern int cs_poll(void *, unsigned, int);
#define NET(op, ...) cs_socketcall(op, (unsigned[]){__VA_ARGS__})

static struct speaker speaker;
static struct local_io io;
static uint8_t input[4097];
static int client;
static char host[24];

static int ready(int fd, int ms)
{
    struct
    {
        int fd;
        short events, returned;
    } p = {fd, 1, 0};
    int r = cs_poll(&p, 1, ms);
    return r > 0 && !(p.returned & 1) ? -1 : r;
}

static int send_all(const void *data, unsigned size)
{
    return NET(9, client, (unsigned)data, size, 0x4000) == (int)size ? 0 : -1;
}

static int receive(unsigned used)
{
    return NET(10, client, (unsigned)(input + used), sizeof(input) - 1 - used, 0);
}

static int upgrade(void)
{
    unsigned used = 0;
    uint32_t start = local_ms();
    while (used < sizeof(input) - 1 && local_ms() - start < 3000)
    {
        int r = ready(client, 100);
        if (!r)
        {
            continue;
        }
        if (r < 0 || (r = receive(used)) <= 0 || (unsigned)r > sizeof(input) - 1 - used)
        {
            break;
        }
        for (unsigned i = 0; i < (unsigned)r; ++i)
        {
            if (!input[used++])
            {
                return -1;
            }
        }
        input[used] = 0;
        char *end = strstr((char *)input, "\r\n\r\n");
        if (end)
        {
            char accept[29];
            if (end + 4 != (char *)input + used || call_upgrade((char *)input, host, accept) != 1)
            {
                break;
            }
            char reply[160] = "HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\n"
                              "Connection: Upgrade\r\nSec-WebSocket-Accept: ";
            strcat(reply, accept);
            strcat(reply, "\r\n\r\n");
            return send_all(reply, strlen(reply));
        }
    }
    return -1;
}

static int audio(uint8_t *p, unsigned n)
{
    if (!speaker.active)
    {
        if (n < 3 || n > 26 || p[0] != 1)
        {
            return -1;
        }
        unsigned split = 0;
        for (unsigned i = 1; i < n; ++i)
        {
            if (p[i] < 32 || p[i] > 126)
            {
                return -1;
            }
            if (!split && p[i] == ':')
            {
                split = i;
            }
        }
        if (split < 2 || split > 13 || n - split > 13)
        {
            return -1;
        }
        int r = speaker_start(&speaker, &io.api, p + 1, split - 1,
                              p + split + 1, n - split - 1, local_ms());
        memset(p, 0, n);
        uint8_t response[] = {130, 1, r == 2 ? 2 : r ? 3 : 1};
        return send_all(response, sizeof(response)) || r;
    }
    uint32_t tv[2];
    if (n != 161 || p[0] != 3 || cs_gettimeofday(tv, 0) ||
        speaker_frame(&speaker, p + 1, 160, local_ms(), tv[0]))
    {
        return -1;
    }
    /* Periodic acknowledgement lets the browser detect a stuck speaker. */
    return (speaker.count % 10) ? 0 : send_all("\x82\x01\x04", 3);
}

static void session(void)
{
    if (upgrade())
    {
        return;
    }
    uint32_t start = local_ms();
    unsigned used = 0;
    while (speaker.active || local_ms() - start < 4000)
    {
        if (speaker.active)
        {
            speaker_tick(&speaker, local_ms());
            if (!speaker.active)
            {
                return;
            }
        }
        int r = ready(client, 80);
        if (!r)
        {
            continue;
        }
        if (r < 0 || (r = receive(used)) <= 0 || (unsigned)r > sizeof(input) - 1 - used)
        {
            return;
        }
        used += r;
        while (used)
        {
            uint8_t *p;
            unsigned n, op;
            int bytes = call_decode(input, used, &p, &n, &op);
            if (bytes < 0 || (bytes && op == 8))
            {
                return;
            }
            if (!bytes)
            {
                break;
            }
            if (op == 9)
            {
                uint8_t pong[127];
                if (send_all(pong, call_encode(pong, 10, p, n)))
                {
                    return;
                }
            }
            if (op == 2 && audio(p, n))
            {
                return;
            }
            used -= bytes;
            memmove(input, input + bytes, used);
        }
    }
}

static int private_ip(const uint8_t *ip)
{
    return ip[0] == 10 || (ip[0] == 172 && (ip[1] & 240) == 16) ||
           (ip[0] == 192 && ip[1] == 168);
}

static int address(int fd, uint8_t ip[8])
{
    uint8_t a[40] = "eth0", m[40] = "eth0";
    if (cs_ioctl(fd, 0x8915, a) || cs_ioctl(fd, 0x891b, m) ||
        a[16] != 2 || !private_ip(a + 20) || m[20] != 255)
    {
        return -1;
    }
    memcpy(ip, a + 20, 4);
    memcpy(ip + 4, m + 20, 4);
    return 0;
}

static void listen_lan(int fd)
{
    uint8_t addr[16] = {2, 0, 0x1f, 0x91}, ip[8], current[8];
    if (address(fd, ip))
    {
        return;
    }
    memcpy(addr + 4, ip, 4);
    int one = 1;
    if (cs_fcntl(fd, 4, 04000) ||
        NET(14, fd, 1, 2, (unsigned)&one, 4) ||
        NET(2, fd, (unsigned)addr, 16) || NET(4, fd, 1))
    {
        return;
    }
    unsigned off = 0;
    for (unsigned i = 0; i < 4; ++i)
    {
        unsigned v = ip[i];
        if (i)
        {
            host[off++] = '.';
        }
        if (v >= 100)
        {
            host[off++] = '0' + v / 100;
        }
        if (v >= 10)
        {
            host[off++] = '0' + v / 10 % 10;
        }
        host[off++] = '0' + v % 10;
    }
    strcpy(host + off, ":8081");
    cs_write(1, "CS TALK READY\n", 14);
    while (!address(fd, current) && !memcmp(ip, current, 8))
    {
        int r = ready(fd, 2000);
        if (r < 0)
        {
            break;
        }
        if (!r)
        {
            continue;
        }
        unsigned size = 16;
        client = NET(5, fd, (unsigned)addr, (unsigned)&size);
        if (client < 0)
        {
            continue;
        }
        int allowed = size == 16 && private_ip(addr + 4) && memcmp(ip, addr + 4, 4);
        for (unsigned i = 0; i < 4; ++i)
        {
            if ((ip[i] ^ addr[4+i]) & ip[4+i])
            {
                allowed = 0;
            }
        }
        if (allowed && !cs_fcntl(client, 4, 04000) && !NET(14, client, 6, 1, (unsigned)&one, 4))
        {
            session();
            speaker_stop(&speaker);
            memset(input, 0, sizeof(input));
        }
        cs_close(client);
    }
}

int ram_test(void)
{
    local_init(&io, 80, 0);
    for (;;)
    {
        cs_poll(NULL, 0, 2000);
        int fd = NET(1, 2, 1, 0);
        if (fd >= 0)
        {
            listen_lan(fd);
            cs_close(fd);
        }
    }
}
