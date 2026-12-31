/* RAM-only test harness. No credentials, listening sockets or speaker command. */
#include "local_io.h"
#include <string.h>

void *memset(void *dst, int value, size_t len)
{
    uint8_t *p = dst;
    while (len--)
    {
        *p++ = value;
    }
    return dst;
}

void *memcpy(void *dst, const void *src, size_t len)
{
    uint8_t *p = dst;
    const uint8_t *q = src;
    while (len--)
    {
        *p++ = *q++;
    }
    return dst;
}

int memcmp(const void *left, const void *right, size_t len)
{
    const uint8_t *p = left;
    const uint8_t *q = right;
    while (len--)
    {
        if (*p != *q)
        {
            return *p - *q;
        }
        ++p;
        ++q;
    }
    return 0;
}

#ifndef SERIAL_TEST
extern int check_http(void);

static void report(const char *text)
{
    unsigned n = 0;
    while (text[n])
    {
        ++n;
    }
    cs_write(1, text, n);
}

static void number(int n)
{
    char buf[13];
    unsigned v = n < 0 ? 0u - (unsigned)n : (unsigned)n;
    unsigned i = sizeof(buf);
    buf[--i] = '\n';
    do
    {
        unsigned div = ((uint64_t)v * 0xcccccccdu) >> 35;
        buf[--i] = '0' + (v - div * 10);
        v = div;
    } while (v);
    if (n < 0)
    {
        buf[--i] = '-';
    }
    cs_write(1, buf + i, sizeof(buf) - i);
}

static volatile uint8_t scratch[256 * 1024];

static int memory_test(void)
{
    for (unsigned i = 0; i < sizeof(scratch); i++)
    {
        if (scratch[i])
        {
            return -1;
        }
        scratch[i] = (uint8_t)(i ^ (i >> 8) ^ (i >> 16));
    }
    for (unsigned i = 0; i < sizeof(scratch); i++)
    {
        if (scratch[i] != (uint8_t)(i ^ (i >> 8) ^ (i >> 16)))
        {
            return -1;
        }
    }
    return 0;
}

struct capture
{
    unsigned frames;
    unsigned ping;
    unsigned stop;
    uint8_t body[160];
};

static int check_packet(void *ctx, enum channel ch, const uint8_t *packet, unsigned size)
{
    struct capture *c = ctx;
    if (ch == CONTROL && size == 23 && !memcmp(packet, "MO_O", 4))
    {
        c->ping += packet[4] == 255;
        c->stop += packet[4] == 13;
        return 0;
    }
    if (ch != MEDIA || size != 200 || memcmp(packet, "MO_V", 4) || packet[4] != 3 ||
        packet[15] != 177 || packet[19] != 177 || packet[36] != 160 ||
        packet[27] != (uint8_t)c->frames || packet[28] != (uint8_t)(c->frames >> 8) ||
        memcmp(c->body, packet + 40, 160))
    {
        return -1;
    }
    c->frames++;
    return 0;
}

static int no_event(void *unused)
{
    (void)unused;
    return 0;
}

static void no_close(void *unused)
{
    (void)unused;
}

static int simulated_audio(void)
{
    struct capture c = {0};
    struct camera_io io = {&c, 0, check_packet, 0, no_event, no_close};
    struct talk_route route = {{&io, 0, 0, 0, 1}, 1};
    struct talk_request req = {TALK_FRAME, 1, c.body, sizeof(c.body), 0, 0, 0, 0};
    uint32_t begin = local_ms();
    for (unsigned i = 0; i < 800; ++i)
    {
        c.body[i & 127] = (uint8_t)i;
        if (talk_post(&route, &io, &req, 40*i, 0) != 204)
        {
            return -1;
        }
    }
    talk_expire(&route, 799*40 + 800);
    unsigned elapsed = local_ms() - begin;
    if (route.owner || c.frames != 800 || c.ping != 1 || c.stop != 1 || !begin)
    {
        return -1;
    }
    report("800 synthetic frames, ms=");
    number(elapsed);
    return 0;
}

static int hello(int ethernet)
{
    struct local_io io;
    local_init(&io, 80, ethernet);
    uint8_t request[23] = "MO_O";
    uint8_t response[23];
    int result = io.api.open_local(&io, CONTROL);
    if (!result)
    {
        result = -201;
        if (!io.api.send_exact(&io, CONTROL, request, sizeof(request)) &&
            !io.api.read_exact(&io, CONTROL, response, sizeof(response)) &&
            !memcmp(response, "MO_O", 4) && response[4] == 1 && response[5] == 0 &&
            response[15] >= 2 && !response[16] && !response[17] && !response[18] &&
            !io.api.read_exact(&io, CONTROL, response, 2) && !response[0] && !response[1])
        {
            result = io.api.open_local(&io, MEDIA);
        }
    }
    io.api.close_all(&io);
    report(ethernet ? "Local Ethernet hello and second socket=" : "Loopback hello and second socket=");
    number(result);
    return result;
}

int ram_test(void)
{
    if (memory_test())
    {
        report("Memory test failed\n");
        return 1;
    }
    report("256 KiB RAM OK\n");
    if (simulated_audio())
    {
        report("Packet test failed\n");
        return 1;
    }
    int line = check_http();
    if (line)
    {
        report("HTTP test failed at ");
        number(line);
        return 1;
    }
    report("HTTP session tests OK\n");
    if (hello(0) && hello(1))
    {
        report("Local transport unavailable\n");
        return 1;
    }
    report("CS BENCH OK\n");
    return 0;
}
#endif
