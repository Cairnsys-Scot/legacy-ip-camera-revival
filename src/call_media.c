#include "call_media.h"
#include <string.h>

void media_set(struct call_media *m, unsigned flags, uint32_t now)
{
    if (!(flags & LISTEN))
    {
        m->pending = m->used = 0;
    }
    if (!(flags & VIDEO))
    {
        m->size = m->sent = m->complete = m->last = 0;
    }
    if ((flags ^ m->flags) & VIDEO)
    {
        m->next = now;
    }
    m->flags = flags;
}

static int audio_valid(const uint8_t *p)
{
    if (p[5] || p[6] || p[13] != 130 || p[23] != 144 || p[24] != 2 || p[25] || p[26])
    {
        return 0;
    }
    unsigned code = p[34] & 63, mode = p[34] >> 6;
    if (mode == 3 || (code != (mode ? 8u : 0u) && code != 11 && code != 16 &&
        code != 22 && code != 24 && code != 32 && code != 44 && code != 48))
    {
        return 0;
    }
    for (unsigned i = 31; i < 687; i += 164)
    {
        if (p[i + 2] > 88 || p[i + 3] != p[34])
        {
            return 0;
        }
    }
    return 1;
}

void media_asf(struct call_media *m, const uint8_t *data, unsigned len)
{
    static const uint8_t magic[] = {130, 0, 0, 16, 125};
    if (!(m->flags & LISTEN))
    {
        return;
    }
    while (len)
    {
        if (m->used < sizeof(magic))
        {
            uint8_t b = *data++;
            --len;
            if (magic[m->used] == b)
            {
                m->tail[m->used++] = b;
            }
            else
            {
                m->used = b == 130;
                m->tail[0] = 130;
            }
            continue;
        }
        unsigned take = sizeof(m->tail) - m->used;
        if (take > len)
        {
            take = len;
        }
        memcpy(m->tail + m->used, data, take);
        m->used += take;
        data += take;
        len -= take;
        if (m->used == sizeof(m->tail))
        {
            uint8_t *p = m->tail;
            if (p[22] == 8 && (p[13] == 129 || audio_valid(p)))
            {
                if (p[13] == 130)
                {
                    if (m->pending == 32)
                    {
                        ++m->head;
                        --m->pending;
                    }
                    memcpy(m->audio[(m->head + m->pending++) & 31], p + 31, AUDIO_SIZE);
                }
                m->used = 0;
            }
            else
            {
                unsigned i = 1;
                while (i < m->used)
                {
                    unsigned check = m->used - i;
                    if (!memcmp(p + i, magic, check < sizeof(magic) ? check : sizeof(magic)))
                    {
                        break;
                    }
                    ++i;
                }
                m->used -= i;
                for (unsigned j = 0; j < m->used; ++j)
                {
                    p[j] = p[i + j];
                }
            }
        }
    }
}

/* snapshot.cgi produces one JPEG. Reject oversize, missing or truncated images. */
int media_jpeg(struct call_media *m, const uint8_t *data, unsigned len)
{
    if (m->complete)
    {
        return 1;
    }
    while (len--)
    {
        unsigned b = *data++;
        if (!m->size)
        {
            if (m->last == 255 && b == 216)
            {
                m->jpeg[m->size++] = 255;
                m->jpeg[m->size++] = 216;
            }
        }
        else
        {
            if (m->size == JPEG_LIMIT)
            {
                return -1;
            }
            m->jpeg[m->size++] = b;
            if (m->last == 255 && b == 217)
            {
                m->complete = 1;
                return 1;
            }
        }
        m->last = b;
    }
    return 0;
}

#ifdef CAMERA_VIEWER
/* Limit time spent encrypting each JPEG slice. Start conservatively. Back
   off on late audio or expensive writes. Recover only after stable sends. */
void media_feedback(struct call_media *m, uint32_t cost)
{
    if (!(m->flags & (LISTEN | TALK)))
    {
        return;
    }
    if (m->pressure || cost >= 30)
    {
        m->pressure = m->good = 0;
        m->slice_ms = m->slice_ms >= 60 ? 72 : m->slice_ms + 12;
    }
    else if (++m->good >= 8)
    {
        m->good = 0;
        if (m->slice_ms >= 28 && cost * 2 < m->slice_ms)
        {
            m->slice_ms -= 4;
        }
    }
}
#endif

unsigned media_next(struct call_media *m, uint32_t now, uint8_t out[SLICE + 1])
{
    if (m->pending)
    {
        out[0] = 2;
        memcpy(out + 1, m->audio[m->head++ & 31], AUDIO_SIZE);
        --m->pending;
        return 1 + AUDIO_SIZE;
    }
    if (!(m->flags & VIDEO) || !m->complete || (int32_t)(now - m->next) < 0)
    {
        return 0;
    }
    unsigned n = m->size - m->sent;
    if (n > SLICE)
    {
        n = SLICE;
    }
    if (!m->sent)
    {
        m->since = now;
    }
    memcpy(out + 1, m->jpeg + m->sent, n);
    m->sent += n;
    /* No catch-up bursts. Return to the event loop between slices. */
    int call = m->flags & (LISTEN | TALK);
#ifdef CAMERA_VIEWER
    m->next = now + (call ? m->slice_ms : 0);
#else
    m->next = now + (call ? (m->slice_ms ? m->slice_ms : 40) : 16);
#endif
    out[0] = 3;
    if (m->sent == m->size)
    {
        out[0] = 4;
#ifdef CAMERA_VIEWER
        uint32_t limit = m->since + (call ? 160 : 100);
#else
        uint32_t limit = m->since + (call ? 500 : 150);
#endif
        if ((int32_t)(limit - m->next) > 0)
        {
            m->next = limit;
        }
        m->sent = m->size = m->complete = m->last = 0;
    }
    return n + 1;
}
