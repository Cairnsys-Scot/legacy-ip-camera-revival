#include "call_ws.h"
#include <string.h>
#include <mbedtls/sha1.h>
#include <mbedtls/base64.h>

static int equal(const char *a, const char *b)
{
    while (*a || *b)
    {
        unsigned x = (unsigned char)*a++, y = (unsigned char)*b++;
        if (x >= 'A' && x <= 'Z')
        {
            x += 32;
        }
        if (y >= 'A' && y <= 'Z')
        {
            y += 32;
        }
        if (x != y)
        {
            return 0;
        }
    }
    return 1;
}

static int has_upgrade(char *s)
{
    for (;;)
    {
        char *comma = strchr(s, ',');
        if (comma)
        {
            *comma = 0;
        }
        while (*s == ' ')
        {
            ++s;
        }
        if (equal(s, "upgrade"))
        {
            return 1;
        }
        if (!comma)
        {
            return 0;
        }
        s = comma + 1;
    }
}

int call_upgrade(char *buf, const char *host, char accept[29])
{
    char *line = strstr(buf, "\r\n");
    if (!line)
    {
        return -1;
    }
    *line = 0;
    int ws = !strcmp(buf, "GET /call HTTP/1.1");
#ifdef MIC_VIEWER
    int post = !strcmp(buf, "POST / HTTP/1.1");
    unsigned length = 0;
#else
    const int post = 0;
#endif
    if (!ws && !post && strcmp(buf, "GET / HTTP/1.1"))
    {
        return -1;
    }
    char *key = NULL;
    unsigned seen = 0;
    for (;;)
    {
        char *name = line + 2;
        line = strstr(name, "\r\n");
        if (!line)
        {
            return -1;
        }
        if (line == name)
        {
            break;
        }
        *line = 0;
        char *value = strchr(name, ':');
        if (!value || value == name)
        {
            return -1;
        }
        for (char *p = name; p < value; ++p)
        {
            if (*p <= 32 || *p >= 127)
            {
                return -1;
            }
        }
        *value++ = 0;
        while (*value == ' ')
        {
            ++value;
        }
        unsigned bit = 0;
        if (equal(name, "host"))
        {
            bit = !strcmp(value, host) ? 1 : 0;
        }
        else if (equal(name, "origin"))
        {
#ifndef HTTP_SPEAKER
            if (!post)
            {
                bit = !strncmp(value, "https://", 8) && !strcmp(value + 8, host) ? 2 : 0;
            }
            else
#endif
            {
                const char *port = strchr(host, ':');
                bit = port && !strncmp(value, "http://", 7) && strlen(value + 7) == (size_t)(port - host) &&
                      !memcmp(value + 7, host, port - host) ? 2 : 0;
            }
        }
        else if (equal(name, "upgrade"))
        {
            bit = equal(value, "websocket") ? 4 : 0;
        }
        else if (equal(name, "connection"))
        {
            bit = !ws || has_upgrade(value) ? 8 : 0;
        }
        else if (equal(name, "sec-websocket-version"))
        {
            bit = !strcmp(value, "13") ? 16 : 0;
        }
        else if (equal(name, "sec-websocket-key"))
        {
            key = value;
            bit = 32;
        }
#ifdef MIC_VIEWER
        else if (post && equal(name, "content-length"))
        {
            for (; *value; ++value)
            {
                if (*value < '0' || *value > '9' || length > 9)
                {
                    return -1;
                }
                length = length * 10 + *value - '0';
            }
            bit = 64;
        }
#endif
        else if (equal(name, "transfer-encoding") || equal(name, "content-length"))
        {
            return -1;
        }
        else
        {
            continue;
        }
        if (!bit || (seen & bit))
        {
            return -1;
        }
        seen |= bit;
    }
#ifdef MIC_VIEWER
    if (post)
    {
        return (seen & ~8u) == 67 && strlen(line + 2) == length ? 2 : -1;
    }
#endif
    if (!ws)
    {
        return (seen & 1) && !(seen & (4 | 16 | 32)) ? 0 : -1;
    }
    unsigned char block[60], digest[20];
    size_t n;
    if (seen != 63 || !key || strlen(key) != 24 ||
        mbedtls_base64_decode(block, sizeof(block), &n, (unsigned char *)key, 24) || n != 16)
    {
        return -1;
    }
    /* RFC 6455 handshake only. TLS provides transport security. */
    memcpy(block, key, 24);
    memcpy(block + 24, "258EAFA5-E914-47DA-95CA-C5AB0DC85B11", 36);
    if (mbedtls_sha1(block, sizeof(block), digest) ||
        mbedtls_base64_encode((unsigned char *)accept, 29, &n, digest, 20) || n != 28)
    {
        return -1;
    }
    accept[28] = 0;
    return 1;
}

int call_decode(uint8_t *p, unsigned available, uint8_t **body, unsigned *length, unsigned *op)
{
    if (available < 2)
    {
        return 0;
    }
    *op = p[0] & 15;
    unsigned n = p[1] & 127, header = 2;
    if ((p[0] & 240) != 128 || !(p[1] & 128) ||
        (*op != 2 && *op != 8 && *op != 9 && *op != 10) ||
        n == 127 || (*op != 2 && n > 125))
    {
        return -1;
    }
    if (n == 126)
    {
        if (available < 4)
        {
            return 0;
        }
        n = p[2] * 256 + p[3];
        header = 4;
        if (n < 126 || n > 161)
        {
            return -1;
        }
    }
    if (available < n + header + 4)
    {
        return 0;
    }
    *body = p + header + 4;
    *length = n;
    for (unsigned i = 0; i < n; ++i)
    {
        (*body)[i] ^= p[header + (i & 3)];
    }
    return header + 4 + n;
}

unsigned call_encode(uint8_t *out, unsigned opcode, const uint8_t *msg, unsigned n)
{
    unsigned off = n > 125 ? 4 : 2;
    out[0] = 128 | opcode;
    out[1] = n > 125 ? 126 : n;
    if (off == 4)
    {
        out[2] = n >> 8;
        out[3] = n;
    }
    memcpy(out + off, msg, n);
    return off + n;
}
