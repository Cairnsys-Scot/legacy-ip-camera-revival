#include "speaker.h"
#include <string.h>

static void le32(uint8_t *p, uint32_t n)
{
    p[0] = (uint8_t)n;
    p[1] = (uint8_t)(n >> 8);
    p[2] = (uint8_t)(n >> 16);
    p[3] = (uint8_t)(n >> 24);
}

static void header(uint8_t *out, enum channel channel, unsigned op, unsigned size)
{
    memset(out, 0, 23);
    memcpy(out, channel == MEDIA ? "MO_V" : "MO_O", 4);
    out[4] = (uint8_t)op;
    le32(out + 15, size);
    le32(out + 19, size);
}

static int send_control(const struct camera_io *io, unsigned op, const uint8_t *data, unsigned size)
{
    uint8_t packet[23 + 26];
    if (size > 26)
    {
        return -1;
    }
    header(packet, CONTROL, op, size);
    if (size)
    {
        memcpy(packet + 23, data, size);
    }
    int error = io->send_exact(io->context, CONTROL, packet, 23 + size);
    volatile uint8_t *wipe = packet;
    for (unsigned i = 0; i < sizeof(packet); ++i)
    {
        wipe[i] = 0;
    }
    return error;
}

static int read_reply(const struct camera_io *io, unsigned expected, uint8_t *stream)
{
    /* The vendor emits optional status records 25 and 28 after authentication. */
    unsigned allowed = expected == 12 ? 3 : 0;
    uint8_t buf[64];
    for (;;)
    {
        if (io->read_exact(io->context, CONTROL, buf, 23) ||
            memcmp(buf, "MO_O", 4) || buf[5] || buf[17] || buf[18])
        {
            return -1;
        }
        unsigned op = buf[4];
        unsigned remaining = buf[15] + (buf[16] << 8);
        if (remaining > 4096)
        {
            return -1;
        }
        int status = 0;
        if (op == expected)
        {
            if (remaining < 2 || io->read_exact(io->context, CONTROL, buf, 2))
            {
                return -1;
            }
            status = buf[0] + (buf[1] << 8);
            remaining -= 2;
            if (stream && !status)
            {
                if (remaining < 4 || io->read_exact(io->context, CONTROL, stream, 4))
                {
                    return -1;
                }
                remaining -= 4;
            }
        }
        else
        {
            unsigned bit = op == 25 ? 1 : op == 28 ? 2 : 0;
            if (!(allowed & bit))
            {
                return -1;
            }
            allowed &= ~bit;
        }
        while (remaining)
        {
            unsigned take = remaining < sizeof(buf) ? remaining : sizeof(buf);
            if (io->read_exact(io->context, CONTROL, buf, take))
            {
                return -1;
            }
            remaining -= take;
        }
        if (op == expected)
        {
            return status;
        }
    }
}

void speaker_stop(struct speaker *s)
{
    if (s->active)
    {
        send_control(s->io, 13, 0, 0);
    }
    if (s->io)
    {
        s->io->close_all(s->io->context);
    }
    memset(s, 0, sizeof(*s));
}

int speaker_start(struct speaker *s, const struct camera_io *io, const uint8_t *user,
                  unsigned nuser, const uint8_t *password, unsigned npass, uint32_t now)
{
    if (s->io || !user || !nuser || nuser > 12 || npass > 12 || (npass && !password))
    {
        return -1;
    }
    s->io = io;
    if (io->open_local(io->context, CONTROL) || send_control(io, 0, 0, 0) ||
        read_reply(io, 1, 0))
    {
        goto failed;
    }
    uint8_t login[26] = {0};
    memcpy(login, user, nuser);
    if (npass)
    {
        memcpy(login + 13, password, npass);
    }
    int error = send_control(io, 2, login, sizeof(login));
    volatile uint8_t *wipe = login;
    for (unsigned i = 0; i < sizeof(login); ++i)
    {
        wipe[i] = 0;
    }
    const uint8_t mode = 1;
    uint8_t stream[27];
    header(stream, MEDIA, 0, 4);
    if (error || read_reply(io, 3, 0) || send_control(io, 11, &mode, 1))
    {
        goto failed;
    }
    int response = read_reply(io, 12, stream + 23);
    if (response)
    {
        speaker_stop(s);
        return response == 2 ? 2 : -1;
    }
    s->active = 1;
    if (io->open_local(io->context, MEDIA) ||
        io->send_exact(io->context, MEDIA, stream, sizeof(stream)))
    {
        goto failed;
    }
    s->last_ms = s->ping_ms = now;
    return 0;
failed:
    speaker_stop(s);
    return -1;
}

void speaker_tick(struct speaker *s, uint32_t now)
{
    if (!s->active)
    {
        return;
    }
    if (now - s->last_ms >= (s->count ? 800u : 2000u) || s->io->poll_control(s->io->context))
    {
        speaker_stop(s);
    }
    else if (now - s->ping_ms >= 20000u)
    {
        if (send_control(s->io, 255, 0, 0))
        {
            speaker_stop(s);
        }
        else
        {
            s->ping_ms = now;
        }
    }
}

int speaker_frame(struct speaker *s, const uint8_t *adpcm, unsigned size, uint32_t now,
                  uint32_t epoch_seconds)
{
    speaker_tick(s, now);
    if (!s->active || !adpcm || size != 160)
    {
        return -1;
    }
    uint8_t packet[200];
    header(packet, MEDIA, 3, 177);
    le32(packet + 23, s->count * 40);
    le32(packet + 27, s->count);
    le32(packet + 31, epoch_seconds);
    packet[35] = 0;
    le32(packet + 36, 160);
    memcpy(packet + 40, adpcm, 160);
    if (s->io->send_exact(s->io->context, MEDIA, packet, sizeof(packet)))
    {
        speaker_stop(s);
        return -1;
    }
    ++s->count;
    s->last_ms = now;
    return 0;
}

void talk_expire(struct talk_route *route, uint32_t now)
{
    speaker_tick(&route->engine, now);
    if (!route->engine.active)
    {
        route->owner = 0;
    }
}

int talk_post(struct talk_route *route, const struct camera_io *io,
              const struct talk_request *request, uint32_t now, uint32_t seconds)
{
    if (!request->handle)
    {
        return 403;
    }
    if (request->action == TALK_START)
    {
        if (request->length)
        {
            return 400;
        }
        talk_expire(route, now);
        if (route->engine.active)
        {
            return 409;
        }
        int result = speaker_start(&route->engine, io, request->user, request->nuser,
                                   request->password, request->npass, now);
        if (result)
        {
            return result == 2 ? 409 : 502;
        }
        route->owner = request->handle;
        return 200;
    }
    if (request->handle != route->owner || !route->engine.active)
    {
        return 403;
    }
    if (request->action == TALK_STOP && !request->length)
    {
        speaker_stop(&route->engine);
        route->owner = 0;
        return 204;
    }
    if (request->action != TALK_FRAME || !request->body || request->length != 160)
    {
        return 400;
    }
    if (speaker_frame(&route->engine, request->body, request->length, now, seconds))
    {
        route->owner = 0;
        return 502;
    }
    return 204;
}
