/* One active HTTPS connection. System builds track the private LAN address.
   RAM builds retain the single-client time limit and provisioning protocol. */
#include "call_crypto.h"
#include "call_local.h"
#include "call_ws.h"
#include <mbedtls/platform_util.h>
#include <string.h>

extern int cs_ioctl(int, int, void *);
extern int cs_socketcall(int, const unsigned *);
extern int cs_close(int);
extern int cs_fcntl(int, int, int);
extern int cs_poll(void *, unsigned, int);

static const uint8_t page[] =
{
#ifdef CAMERA_SYSTEM
#include "system_page.inc"
#elif defined(CAMERA_VIEWER)
#include "viewer_page.inc"
#else
#include "call_page.inc"
#endif
};
static struct call session;
#ifdef MIC_VIEWER
/* One pending navigation on this single-client service. The POST and the
   following WebSocket have separate TLS connections. Bind them to a random
   128-bit nonce, the same LAN peer and a short, single-use window. */
static uint8_t pending[42], owner[4], client[4];
static unsigned pending_size;
static uint32_t queued;

static void discard_login(void)
{
    mbedtls_platform_zeroize(pending, sizeof(pending));
    pending_size = 0;
}

static int queue_login(const char *body)
{
    unsigned n = strlen(body);
    if (n < 45 || n > 91 || !(n & 1) || memcmp(body, "join=", 5) || strcmp(body + n - 2, "\r\n"))
    {
        return -1;
    }
    discard_login();
    const char *digits = "0123456789abcdef";
    for (unsigned i = 5; i < n - 2; i += 2)
    {
        const char *a = strchr(digits, body[i]), *b = strchr(digits, body[i + 1]);
        if (!a || !b)
        {
            discard_login();
            return -1;
        }
        pending[(i - 5) / 2] = ((a - digits) << 4) | (b - digits);
    }
    memcpy(owner, client, 4);
    queued = local_ms();
    pending_size = (n - 7) / 2;
    return 0;
}

static int viewer_input(uint8_t *p, unsigned n)
{
    if (n != 17 || *p != 17)
    {
        return call_input(&session, p, n);
    }
    if (!pending_size || session.logged || local_ms() - queued >= 30000 ||
        memcmp(client, owner, 4) || memcmp(p + 1, pending, 16))
    {
        return -1;
    }
    int result = call_input(&session, pending + 16, pending_size - 16);
    discard_login();
    return result;
}
#else
#define viewer_input(p, n) call_input(&session, p, n)
#endif

static mbedtls_ssl_context tls;
static char host[24], http[4097];
static uint8_t input[1024], message[SLICE + 1], wire[SLICE + 5];
#ifdef CAMERA_SYSTEM
static int listener = -1;
static uint32_t checked;
static int rebound;

static int private_ip(const uint8_t *ip)
{
    return ip[0] == 10 || (ip[0] == 172 && (ip[1] & 240) == 16) ||
           (ip[0] == 192 && ip[1] == 168);
}

static int network(int fd, int initial)
{
    uint8_t addr[40] = "eth0", mask[40] = "eth0";
    if (cs_ioctl(fd, 0x8915, addr) || cs_ioctl(fd, 0x891b, mask) ||
        addr[16] != 2 || !private_ip(addr + 20) || mask[20] != 255)
    {
        return -1;
    }
    if (initial)
    {
        memcpy(identity.address, addr + 20, 4);
        memcpy(identity.peer, mask + 20, 4);
    }
    return memcmp(identity.address, addr + 20, 4) || memcmp(identity.peer, mask + 20, 4);
}

static int allowed_peer(const uint8_t *ip)
{
    if (!private_ip(ip) || !memcmp(ip, identity.address, 4))
    {
        return 0;
    }
    for (unsigned i = 0; i < 4; ++i)
    {
        if ((ip[i] ^ identity.address[i]) & identity.peer[i])
        {
            return 0;
        }
    }
    return 1;
}
#else
static uint32_t started;
static int allowed_peer(const uint8_t *ip)
{
    return !memcmp(ip, identity.peer, 4);
}
#endif
static int sock;
static unsigned milestones;

static void mark(unsigned bit)
{
    if (!(milestones & bit))
    {
        milestones |= bit;
        report_code("CS STEP ", bit);
    }
}

static int live(void)
{
#ifdef CAMERA_SYSTEM
    uint32_t now = local_ms();
    if (!rebound && now - checked >= 2000)
    {
        checked = now;
        rebound = network(listener, 0);
    }
    return !rebound;
#elif defined(CAMERA_VIEWER)
    unsigned minutes = identity.minutes;
    return local_ms() - started < (minutes >= 5 && minutes <= 480 ? minutes : 5) * 60000u;
#else
    return local_ms() - started < 300000u;
#endif
}

static int wait_fd(int fd, int mask, int ms)
{
    struct
    {
        int fd;
        short events, returned;
    } p = {fd, mask, 0};
    int r = cs_poll(&p, 1, ms);
    return r > 0 && !(p.returned & mask) ? -1 : r;
}

static int send_bytes(void *ctx, const unsigned char *p, size_t n)
{
    (void)ctx;
    int rc = cs_socketcall(9, (unsigned[]){sock, (unsigned)p, n, 0x4000});
    if (rc == -11 || rc == -4)
    {
        return MBEDTLS_ERR_SSL_WANT_WRITE;
    }
    return rc <= 0 ? -1 : rc;
}

static int read_bytes(void *ctx, unsigned char *p, size_t n)
{
    (void)ctx;
    int rc = cs_socketcall(10, (unsigned[]){sock, (unsigned)p, n, 0});
    if (rc == -11 || rc == -4)
    {
        return MBEDTLS_ERR_SSL_WANT_READ;
    }
    return rc < 0 ? -1 : rc;
}

static int retry(int rc, unsigned timeout)
{
    if (rc == MBEDTLS_ERR_SSL_WANT_READ || rc == MBEDTLS_ERR_SSL_WANT_WRITE)
    {
        return wait_fd(sock, rc == MBEDTLS_ERR_SSL_WANT_READ ? 1 : 4, timeout) >= 0;
    }
    return 0;
}

static int write_all(const uint8_t *p, unsigned n)
{
    uint32_t start = local_ms();
    while (live() && n && local_ms() - start < (session.logged ? 180u : 4000u))
    {
        int rc = mbedtls_ssl_write(&tls, p, n < 2048 ? n : 2048);
        if (rc > 0)
        {
            p += rc;
            n -= rc;
        }
        else if (!retry(rc, 10))
        {
            return -1;
        }
    }
    return n ? -1 : 0;
}

static int send_message(unsigned op, uint8_t *msg, unsigned n)
{
    if (n > sizeof(message))
    {
        return -1;
    }
    return write_all(wire, call_encode(wire, op, msg, n));
}

static void stream(void)
{
    unsigned used = 0;
    uint32_t last = local_ms();
    while (live() && local_ms() - last < 6000)
    {
        int rc = mbedtls_ssl_read(&tls, input + used, sizeof(input) - used);
        if (rc > 0)
        {
            used += rc;
            while (used)
            {
                uint8_t *p = NULL;
                unsigned n = 0, op = 0;
                rc = call_decode(input, used, &p, &n, &op);
                if (rc < 0 || op == 8)
                {
                    return;
                }
                if (!rc)
                {
                    break;
                }
                if (op == 9 && send_message(10, p, n))
                {
                    return;
                }
                if (op == 2)
                {
                    last = local_ms();
                    int error = viewer_input(p, n);
                    if (error > 0)
                    {
                        mark(64u << error);
                    }
                    if (!error && n == 161)
                    {
                        mark(32);
                    }
                    if (error < 0 || (error && send_message(2, (uint8_t[]){6, error}, 2)))
                    {
                        return;
                    }
                }
                used -= rc;
                memmove(input, input + rc, used);
                mbedtls_platform_zeroize(input + used, rc);
            }
        }
        else if (rc != MBEDTLS_ERR_SSL_WANT_READ)
        {
            return;
        }
#ifdef CAMERA_VIEWER
        /* Drain already-decrypted microphone input before another picture slice. */
        if (rc > 0 && mbedtls_ssl_get_bytes_avail(&tls))
        {
            continue;
        }
#endif
        int size = call_step(&session, local_ms(), message);
        if (size < 0)
        {
            mark(128);
            send_message(2, (uint8_t[]){6, 1}, 2);
            return;
        }
#ifdef CAMERA_VIEWER
        uint32_t before = local_ms();
#endif
        if (size && send_message(2, message, size))
        {
            return;
        }
#ifdef CAMERA_VIEWER
        if (size && (message[0] == 3 || message[0] == 4))
        {
            media_feedback(&session.media, local_ms() - before);
        }
#endif
        if (size && (message[0] == 1 || message[0] == 2 || message[0] == 4))
        {
            mark(message[0] == 1 ? 4 : message[0] == 2 ? 8 : 16);
        }
        if (size && message[0] == 6)
        {
            mark(64u << message[1]);
        }
        if (!size && rc == MBEDTLS_ERR_SSL_WANT_READ && wait_fd(sock, 1, 5) < 0)
        {
            return;
        }
    }
}

static void serve(void)
{
    uint32_t t = local_ms();
    int rc;
    while ((rc = mbedtls_ssl_handshake(&tls)))
    {
        if (!live() || local_ms() - t >= 12000 || !retry(rc, 100))
        {
            return;
        }
    }
    t = local_ms();
    unsigned n = 0;
    while (live() && local_ms() - t < 3000 && n < sizeof(http) - 1)
    {
        rc = mbedtls_ssl_read(&tls, (uint8_t *)http + n, sizeof(http) - 1 - n);
        if (rc <= 0)
        {
            if (retry(rc, 50))
            {
                continue;
            }
            return;
        }
        for (int i = 0; i < rc; ++i)
        {
            if (!http[n + i])
            {
                return;
            }
        }
        n += rc;
        http[n] = 0;
        char *end = strstr(http, "\r\n\r\n");
        if (!end)
        {
            continue;
        }
#ifdef MIC_VIEWER
        if (!strncmp(http, "POST ", 5))
        {
            if (http + n - (end + 4) < 2 || memcmp(http + n - 2, "\r\n", 2))
            {
                continue;
            }
        }
        else
#endif
        if (end + 4 != http + n)
        {
            return;
        }
        char accept[29];
        rc = call_upgrade(http, host, accept);
#ifdef MIC_VIEWER
        if (rc == 2)
        {
            rc = queue_login(end + 4);
        }
#endif
        if (!rc)
        {
            if (!write_all(page, sizeof(page)))
            {
                mark(1);
            }
        }
        else if (rc == 1)
        {
            char reply[160] = "HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\n"
                              "Connection: Upgrade\r\nSec-WebSocket-Accept: ";
            strcat(reply, accept);
            strcat(reply, "\r\n\r\n");
            if (!write_all((uint8_t *)reply, strlen(reply)))
            {
                mark(2);
                stream();
            }
        }
        return;
    }
}

static int bind_lan(int fd)
{
    uint8_t addr[16] = {2, 0, 0x20, 0xfb};
#ifdef CAMERA_SYSTEM
    if (network(fd, 0))
    {
        return -1;
    }
    memcpy(addr + 4, identity.address, 4);
#else
    uint8_t req[40] = "eth0";
    if (cs_ioctl(fd, 0x8915, req) || req[16] != 2 ||
        memcmp(req + 20, identity.peer, 3) || !memcmp(req + 20, identity.peer, 4) ||
        req[20] != 192 || req[21] != 168 || !identity.peer[3] || identity.peer[3] == 255)
    {
        return -1;
    }
    memcpy(addr + 4, req + 20, 4);
#endif
    unsigned off = 0;
    for (unsigned i = 4; i < 8; ++i)
    {
        unsigned v = addr[i];
        if (i != 4)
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
    strcpy(host + off, ":8443");
    return cs_fcntl(fd, 4, 04000) ||
           cs_socketcall(2, (unsigned[]){fd, (unsigned)addr, sizeof(addr)}) ||
           cs_socketcall(4, (unsigned[]){fd, 2});
}

static int run_service(void)
{
#ifdef CAMERA_SYSTEM
    int fd = cs_socketcall(1, (unsigned[]){2, 1, 0});
    if (fd < 0 || network(fd, 1))
    {
        if (fd >= 0)
        {
            cs_close(fd);
        }
        return 1;
    }
#endif
    int rc = crypto_start();
    if (rc)
    {
        report_code("CS TLS ERROR ", rc);
#ifdef CAMERA_SYSTEM
        cs_close(fd);
        crypto_stop();
#endif
        return 1;
    }
#ifndef CAMERA_SYSTEM
    int fd = cs_socketcall(1, (unsigned[]){2, 1, 0});
#endif
    if (fd < 0 || bind_lan(fd))
    {
        if (fd >= 0)
        {
            cs_close(fd);
        }
        crypto_stop();
        return 1;
    }
#ifdef CAMERA_SYSTEM
    listener = fd;
    checked = local_ms();
    rebound = 0;
    milestones = 0;
#else
    started = local_ms();
#endif
    cs_write(1, "CS HTTPS READY\n", 15);
    while (live())
    {
#ifdef MIC_VIEWER
        if (pending_size && local_ms() - queued >= 30000)
        {
            discard_login();
        }
#endif
        int event = wait_fd(fd, 1, 100);
        if (event < 0)
        {
            break;
        }
        if (!event)
        {
            continue;
        }
        uint8_t peer[16];
        unsigned size = sizeof(peer);
        sock = cs_socketcall(5, (unsigned[]){fd, (unsigned)peer, (unsigned)&size});
        if (sock < 0)
        {
            continue;
        }
        int one = 1;
        if (size == sizeof(peer) && allowed_peer(peer + 4) &&
            !cs_fcntl(sock, 4, 04000) &&
            !cs_socketcall(14, (unsigned[]){sock, 6, 1, (unsigned)&one, 4}))
        {
#ifdef MIC_VIEWER
            memcpy(client, peer + 4, 4);
#endif
            call_init(&session);
            mbedtls_ssl_init(&tls);
            if (!mbedtls_ssl_setup(&tls, &server_config))
            {
                mbedtls_ssl_set_bio(&tls, &sock, send_bytes, read_bytes, NULL);
                serve();
                mbedtls_ssl_close_notify(&tls);
            }
            call_close(&session);
            mbedtls_ssl_free(&tls);
            mbedtls_platform_zeroize(input, sizeof(input));
            mbedtls_platform_zeroize(http, sizeof(http));
            mbedtls_platform_zeroize(wire, sizeof(wire));
            mbedtls_platform_zeroize(message, sizeof(message));
        }
        cs_close(sock);
    }
    cs_close(fd);
    crypto_stop();
#ifndef CAMERA_SYSTEM
    cs_write(1, "CS CALL OK\n", 11);
#endif
    return 0;
}

int ram_test(void)
{
#ifdef CAMERA_SYSTEM
    /* Independent Sash background job. Wait for DHCP without delaying the
       vendor supervisor. Refresh the certificate whenever the binding changes. */
    for (;;)
    {
        cs_poll(NULL, 0, 3000);
        run_service();
    }
#else
    return run_service();
#endif
}
