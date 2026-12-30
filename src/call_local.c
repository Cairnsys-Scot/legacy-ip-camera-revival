/* All camera requests stay on loopback. No user-supplied URL or port. */
#include "call_local.h"
#include <mbedtls/base64.h>
#include <mbedtls/platform_util.h>
#include <string.h>

extern int cs_socketcall(int, const unsigned *);

static void finish(struct http_feed *f)
{
    f->io.api.close_all(&f->io);
    f->ready = f->used = 0;
}

void call_init(struct call *c)
{
    memset(c, 0, sizeof(*c));
#ifdef CAMERA_VIEWER
    c->media.slice_ms = 36;
    local_init(&c->command.io, 80, 0);
    local_init(&c->setting.io, 80, 0);
#else
    c->media.slice_ms = 60;
#endif
    local_init(&c->picture.io, 80, 0);
    local_init(&c->listen.io, 80, 0);
    local_init(&c->output, 80, 0);
}

#ifdef CAMERA_VIEWER
static int command(struct call *, unsigned, unsigned);
#endif

void call_close(struct call *c)
{
    speaker_stop(&c->speaker);
    finish(&c->picture);
    finish(&c->listen);
#ifdef CAMERA_VIEWER
    if (c->moving)
    {
        command(c, 8, 1);
    }
    finish(&c->command);
    finish(&c->setting);
#endif
    mbedtls_platform_zeroize(c, sizeof(*c));
}

static int request(struct call *c, struct http_feed *feed)
{
    struct camera_io *io = &feed->io.api;
    if (io->open_local(io->context, CONTROL))
    {
        finish(feed);
        return -1;
    }
    char msg[224];
    strcpy(msg, feed == &c->picture ? "GET /snapshot.cgi" : "GET /videostream.asf");
#ifdef CAMERA_VIEWER
    if (feed == &c->listen)
    {
        strcat(msg, "?cs_pcm=1");
    }
    if (feed == &c->command)
    {
        unsigned v = c->value;
        if (c->operation == 15)
        {
            strcpy(msg, "GET /get_status.cgi");
        }
        else if (c->operation == 9)
        {
            strcpy(msg, "GET /get_camera_params.cgi");
        }
        else
        {
            if (c->operation == 14)
            {
                strcpy(msg, "GET /set_ftp.cgi?cs_live=");
            }
            else if (c->operation == 8)
            {
                strcpy(msg, "GET /decoder_control.cgi?command=");
            }
            else
            {
                strcpy(msg, "GET /camera_control.cgi?param=0");
                msg[strlen(msg)-1] = '0' + c->operation - 10;
                strcat(msg, "&value=");
            }
            char digits[4], *d = digits + 3;
            *d = 0;
            do
            {
                *--d = '0' + v % 10;
                v /= 10;
            } while (v);
            strcat(msg, d);
        }
    }
    if (feed == &c->setting)
    {
        strcpy(msg, "GET /camera_control.cgi?param=0&value=");
        strcat(msg, c->requested == 2 ? "2" : c->requested == 8 ? "8" : "32");
    }
#endif
    strcat(msg, " HTTP/1.0\r\nHost: 127.0.0.1\r\nAuthorization: Basic ");
    size_t used;
    unsigned off = strlen(msg);
    int rc = mbedtls_base64_encode((uint8_t *)msg + off, sizeof(msg) - off,
                                   &used, c->login, c->user + c->pass + 1);
    if (!rc)
    {
        strcat(msg, "\r\nConnection: close\r\n\r\n");
        rc = io->send_exact(io->context, CONTROL, (uint8_t *)msg, strlen(msg));
    }
    mbedtls_platform_zeroize(msg, sizeof(msg));
    feed->since = local_ms();
    if (rc)
    {
        finish(feed);
    }
    return rc;
}

#ifdef CAMERA_VIEWER
/* Only fixed CGI routes and checked numeric arguments reach loopback. */
static int command(struct call *c, unsigned op, unsigned v)
{
    finish(&c->command);
    c->operation = op;
    c->value = v;
    return request(c, &c->command);
}

static int parameter(const char *body, const char *key, int max)
{
    const char *p = strstr(body, key);
    if (!p)
    {
        return 255;
    }
    p += strlen(key);
    while (*p == ' ')
    {
        ++p;
    }
    if (*p++ != '=')
    {
        return 255;
    }
    while (*p == ' ')
    {
        ++p;
    }
    int v = 0;
    if (*p < '0' || *p > '9')
    {
        return 255;
    }
    while (*p >= '0' && *p <= '9')
    {
        v = v * 10 + *p++ - '0';
        if (v > max)
        {
            return 255;
        }
    }
    return v;
}
#endif

static int read_feed(struct call *c, struct http_feed *f)
{
    uint8_t buf[3072];
    int fd = f->io.fd[CONTROL];
    if (fd < 0)
    {
        return 0;
    }
    for (unsigned round = 0; round < 3; ++round)
    {
        int n = cs_socketcall(10, (unsigned[]){fd, (unsigned)buf, sizeof(buf), 0});
        if (n == -11 || n == -4)
        {
            return 0;
        }
#ifdef CAMERA_VIEWER
        if (!n && f == &c->command && (c->operation == 9 || c->operation == 15) && f->ready == 2 && f->used)
        {
            return 1;
        }
#endif
        if (n <= 0)
        {
            return -1;
        }
        unsigned i = 0;
        while (!f->ready && i < (unsigned)n)
        {
            if (f->used == sizeof(f->header) - 1 || !buf[i])
            {
                return -1;
            }
            f->header[f->used++] = buf[i++];
            if (f->used >= 4 && !memcmp(f->header + f->used - 4, "\r\n\r\n", 4))
            {
                if (f->used < 13 || memcmp(f->header, "HTTP/1.", 7) ||
                    memcmp(f->header + 8, " 200 ", 5))
                {
                    return -1;
                }
                f->ready = 1;
            }
        }
#ifdef CAMERA_VIEWER
        if (f == &c->command && (c->operation == 9 || c->operation == 15))
        {
            if (f->ready)
            {
                if (f->ready == 1)
                {
                    f->used = 0;
                    f->ready = 2;
                }
                if (n - i >= sizeof(f->header) - f->used)
                {
                    return -1;
                }
                memcpy(f->header + f->used, buf + i, n - i);
                f->used += n - i;
                f->header[f->used] = 0;
            }
            continue;
        }
        if (f == &c->setting || f == &c->command)
        {
            if (f->ready)
            {
                return 1;
            }
            continue;
        }
#endif
        if (f == &c->listen)
        {
            media_asf(&c->media, buf + i, n - i);
            if (c->media.pending)
            {
#ifdef CAMERA_VIEWER
                if (local_ms() - c->last_audio > 250)
                {
                    c->media.pressure = 1;
                }
#endif
                c->last_audio = local_ms();
                break;
            }
        }
        else
        {
            int r = media_jpeg(&c->media, buf + i, n - i);
            if (r)
            {
                finish(f);
                return r;
            }
        }
    }
    return 0;
}

static void discard_picture(struct call *c)
{
    finish(&c->picture);
    c->media.last = c->media.size = c->media.sent = c->media.complete = 0;
}

static int login(struct call *c, uint8_t *p, unsigned n)
{
    if (n < 3 || n > 26 || p[0] != 1 || c->user)
    {
        return -1;
    }
    for (unsigned i = 1; i < n; ++i)
    {
        if (p[i] < 32 || p[i] > 126)
        {
            return -1;
        }
        if (p[i] == ':' && !c->user)
        {
            if (i == 1 || i > 13 || n - i - 1 > 12)
            {
                return -1;
            }
            c->user = i - 1;
            c->pass = n - i - 1;
        }
    }
    if (!c->user)
    {
        return -1;
    }
    memcpy(c->login, p + 1, n - 1);
    media_set(&c->media, VIDEO, local_ms());
    return request(c, &c->picture);
}

int call_input(struct call *c, uint8_t *p, unsigned n)
{
    if (!c->logged)
    {
        return login(c, p, n);
    }
    if (n == 1 && *p == 5)
    {
        return 0;
    }
#ifdef CAMERA_VIEWER
    if (n == 2 && p[0] >= 8 && p[0] <= 15)
    {
        unsigned op = p[0], v = p[1];
        if (op == 10)
        {
            if (c->moving && !c->releasing && c->value == v)
            {
                c->renewed = local_ms();
            }
            return 0;
        }
        if (op == 8 && v == 1 && c->moving)
        {
            c->releasing = 1;
            return 0;
        }
        if (c->moving || (c->command.io.fd[CONTROL] >= 0 && !(op == 8 && (v == 1 || v == 27 || v == 29))))
        {
            return 7;
        }
        int manual = op == 8 && (v == 0 || v == 2 || v == 4 || v == 6 || (v >= 90 && v <= 93));
        if (!(manual || (op == 8 && (v == 1 || (v >= 25 && v <= 59) || v == 94 || v == 95)) ||
              (op == 14 && v <= 100) || (op == 15 && !v) ||
              (op == 9 && !v) || (op == 11 && v <= 240 && !(v % 16)) ||
              (op == 12 && v <= 6) || (op == 13 && v <= 2)))
        {
            return 7;
        }
        if (manual)
        {
            c->moving = 1;
            c->releasing = c->retries = 0;
            c->moved = c->renewed = local_ms();
        }
        if (command(c, op, v))
        {
            c->releasing = manual;
            return 7;
        }
        return 0;
    }
    /* Same mapping as the original monitor. Changes are explicit and shared
       by the camera. Never change resolution on login or audio transitions. */
    if (n == 2 && p[0] == 7)
    {
        if ((p[1] != 2 && p[1] != 8 && p[1] != 32) || c->requested ||
            (c->changed && local_ms() - c->changed < 2000))
        {
            return 6;
        }
        c->requested = p[1];
        c->changed = local_ms();
        if (request(c, &c->setting))
        {
            c->requested = 0;
            return 6;
        }
        return 0;
    }
#endif
    if (n == 161 && p[0] == 3)
    {
#ifdef CAMERA_VIEWER
        if (c->speaker.count && local_ms() - c->speaker.last_ms >= 90)
        {
            c->media.pressure = 1;
        }
#endif
        uint32_t tv[2];
        if (!c->speaker.active || cs_gettimeofday(tv, NULL) ||
            speaker_frame(&c->speaker, p + 1, 160, local_ms(), tv[0]))
        {
            return 3;
        }
        return 0;
    }
    if (n != 2 || p[0] != 2 || p[1] > 7)
    {
        return -1;
    }
    unsigned flags = p[1];
    if (!(flags & TALK))
    {
        speaker_stop(&c->speaker);
    }
    if (!(flags & VIDEO))
    {
        discard_picture(c);
    }
    if (!(flags & LISTEN))
    {
        finish(&c->listen);
    }
    int error = 0;
    if ((flags & LISTEN) && c->listen.io.fd[CONTROL] < 0)
    {
        c->last_audio = local_ms();
        if (request(c, &c->listen))
        {
            flags &= ~LISTEN;
            error = 4;
        }
    }
    if ((flags & TALK) && !c->speaker.active)
    {
        int r = speaker_start(&c->speaker, &c->output.api, c->login, c->user,
                              c->login + c->user + 1, c->pass, local_ms());
        if (r)
        {
            flags &= ~TALK;
            error = r == 2 ? 2 : 3;
        }
    }
    media_set(&c->media, flags, local_ms());
    c->controls = 1;
    return error;
}

/* Negative means end the session. The first JPEG verifies the login before
   any media or speaker requests are accepted. */
int call_step(struct call *c, uint32_t now, uint8_t *out)
{
    if (!c->user)
    {
        return 0;
    }
    struct call_media *m = &c->media;
#ifdef CAMERA_VIEWER
    /* Enforce a short tap and expire a lost pointer even during audio. */
    if (c->moving && ((c->releasing && now - c->moved >= 180) ||
                      now - c->renewed >= 850 || now - c->moved >= 10000))
    {
        if (!command(c, 8, 1))
        {
            c->moving = 0;
        }
        else if (++c->retries >= 3)
        {
            return -1;
        }
    }
    if (c->command.io.fd[CONTROL] >= 0)
    {
        int rc = read_feed(c, &c->command);
        if (rc || local_ms() - c->command.since > 1400)
        {
            finish(&c->command);
            if (rc <= 0)
            {
                if (c->operation == 8 && c->value == 1 && ++c->retries < 3)
                {
                    c->moving = c->releasing = 1;
                }
                out[0] = 6;
                out[1] = 7;
                return 2;
            }
            if (c->operation == 15)
            {
                out[0] = 15;
                out[1] = parameter(c->command.header, "var cs_gain", 100);
                out[2] = parameter(c->command.header, "cs_soft", 1);
                return 3;
            }
            if (c->operation == 9)
            {
                const char *body = c->command.header;
                out[0] = 9;
                out[1] = parameter(body, "brightness", 255);
                out[2] = parameter(body, "contrast", 6);
                out[3] = parameter(body, "mode", 2);
                out[4] = parameter(body, "flip", 3);
                return 5;
            }
            out[0] = c->operation;
            out[1] = c->value;
            return 2;
        }
    }
#endif
    speaker_tick(&c->speaker, now);
    if ((m->flags & TALK) && !c->speaker.active)
    {
        media_set(m, m->flags & ~TALK, now);
        out[0] = 6;
        out[1] = 3;
        return 2;
    }
    if ((m->flags & LISTEN) && !m->pending && (read_feed(c, &c->listen) < 0 ||
        local_ms() - c->last_audio > 6000))
    {
        finish(&c->listen);
        media_set(m, m->flags & ~LISTEN, now);
        out[0] = 6;
        out[1] = 4;
        return 2;
    }
    if (c->controls)
    {
        c->controls = 0;
        out[0] = 5;
        out[1] = m->flags;
        return 2;
    }
#ifdef CAMERA_VIEWER
    if (m->pending)
    {
        return media_next(m, now, out);
    }
    if (c->requested)
    {
        int result = read_feed(c, &c->setting);
        if (result || now - c->changed > 2500)
        {
            finish(&c->setting);
            if (result > 0)
            {
                discard_picture(c);
                m->next = now + 350;
                out[0] = 7;
                out[1] = c->requested;
            }
            else
            {
                out[0] = 6;
                out[1] = 6;
            }
            c->requested = 0;
            return 2;
        }
    }
#endif
    if ((m->flags & VIDEO) && !m->complete && !m->pending)
    {
#ifdef CAMERA_VIEWER
        unsigned interval = (m->flags & (LISTEN | TALK)) ? 160u : 100u;
#else
        unsigned interval = (m->flags & (LISTEN | TALK)) ? 500u : 150u;
#endif
        if (c->picture.io.fd[CONTROL] < 0 && (int32_t)(now - m->next) >= 0 &&
            now - c->last_picture >= interval)
        {
            c->last_picture = now;
            if (request(c, &c->picture))
            {
                m->next = now + 500;
            }
        }
        if (c->picture.io.fd[CONTROL] >= 0 && (read_feed(c, &c->picture) < 0 ||
            local_ms() - c->picture.since > 3000))
        {
            discard_picture(c);
            if (!c->logged)
            {
                return -1;
            }
            m->next = now + 750;
            out[0] = 6;
            out[1] = 5;
            return 2;
        }
    }
    if (!c->logged && m->complete)
    {
        c->logged = 1;
        out[0] = 1;
        return 1;
    }
    return media_next(m, now, out);
}
