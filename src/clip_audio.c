/* Microphone-clocked browser audio. The original ASF stream is unchanged. */
#include "clip.h"

extern const char *stock_field(const char *);
extern int stock_header(int, const void *, unsigned);

enum
{
    CLIENTS = 4, BLOCK = 164,
    HISTORY = 128
};
static uint8_t recent[HISTORY][BLOCK] __attribute__((aligned(4)));
static volatile unsigned ready, serial, current, mode;
static int index_value, predictor;

static const int steps[] =
{
    7,8,9,10,11,12,13,14,16,17,19,21,23,25,28,31,34,37,41,45,50,55,60,
    66,73,80,88,97,107,118,130,143,157,173,190,209,230,253,279,307,
    337,371,408,449,494,544,598,658,724,796,876,963,1060,1166,1282,
    1411,1552,1707,1878,2066,2272,2499,2749,3024,3327,3660,4026,4428,
    4871,5358,5894,6484,7132,7845,8630,9493,10442,11487,12635,13899,
    15289,16818,18500,20350,22385,24623,27086,29794,32767
};
static const int change[] = {-1,-1,-1,-1,2,4,6,8};

static void encode(uint8_t *out, const uint8_t *pcm)
{
    int pred = predictor, index = index_value;
    out[0] = pred;
    out[1] = pred >> 8;
    out[2] = index;
    out[3] = current ? sample_hz[current] / 1000 : 0; /* Private browser framing. Stock blocks use zero. */
    for (unsigned i = 0; i < 320; ++i)
    {
        int step = steps[index], delta = step >> 3;
        int diff = (int16_t)(pcm[2*i] | pcm[2*i+1] << 8) - pred;
        int code = 0;
        if (diff < 0)
        {
            code = 8;
            diff = -diff;
        }
        /* Keep IMA's three separate truncations. Combining deltas
           before shifting changes the predictor for odd steps. */
        if (diff >= step)
        {
            diff -= step;
            delta += step;
            code |= 4;
        }
        if (diff >= (step >> 1))
        {
            diff -= step >> 1;
            delta += step >> 1;
            code |= 2;
        }
        if (diff >= (step >> 2))
        {
            delta += step >> 2;
            code |= 1;
        }
        pred += (code & 8) ? -delta : delta;
        pred = pred > 32767 ? 32767 : pred < -32768 ? -32768 : pred;
        index += change[code & 7];
        index = index > 88 ? 88 : index < 0 ? 0 : index;
        if (i & 1)
        {
            out[4+i/2] |= code << 4;
        }
        else
        {
            out[4+i/2] = code;
        }
    }
    predictor = pred;
    index_value = index;
}

/* Retain the partial block across callbacks, including fractional-kHz
   rates. The last 320-sample block is private until fully encoded. */
void clip_wide(const uint8_t *pcm, unsigned id, unsigned format)
{
    static uint8_t partial[640] __attribute__((aligned(4)));
    static unsigned filled;
    if (!pcm || current != id || mode != format)
    {
        ready = filled = 0;
        predictor = index_value = 0;
        current = id;
        mode = format;
        if (!pcm)
        {
            return;
        }
    }
    unsigned span = 640u >> format;
    unsigned left = sample_hz[id] * 2 / 25;
    while (left)
    {
        const uint8_t *block = pcm;
        unsigned n = span;
        if (filled || left < span)
        {
            n = span - filled;
            if (n > left)
            {
                n = left;
            }
            clip_copy(partial + filled, pcm, n);
            block = partial;
            filled += n;
        }
        pcm += n;
        left -= n;
        if (!filled || filled == span)
        {
            uint8_t *out = recent[serial % HISTORY];
            if (!format)
            {
                encode(out, block);
            }
            else
            {
                out[0] = out[1] = out[2] = 0;
                out[3] = (format << 6) | (sample_hz[id] / 1000);
                if (format == 2)
                {
                    clip_copy(out + 4, block, 160);
                }
                else
                {
                    for (unsigned k = 0; k < 160; ++k)
                    {
                        out[4+k] = block[k*2+1] ^ 128;
                    }
                }
            }
            filled = 0;
            if (ready < HISTORY - 1)
            {
                ++ready;
            }
            __asm__ volatile ("" ::: "memory");
            ++serial;
        }
    }
}

/* One producer (microphone thread) and one consumer (the existing network worker).
   Never overwrite a slot while it is being encoded. Keep the recorder
   independent. Reuse half the old encoded history for raw capture. */
enum { PERIODS = 8 };
struct raw_period
{
    unsigned epoch, rate, format;
    uint8_t pcm[PCM_MAX];
};
static struct raw_period periods[PERIODS];
static volatile unsigned written, consumed, epoch;
volatile unsigned clip_overrun, clip_depth;

void clip_enqueue(const uint8_t *pcm, unsigned rate, unsigned format)
{
    unsigned tail = written;
    unsigned depth = tail - consumed;
    if (depth >= PERIODS)
    {
        ++clip_overrun;
        return;
    }
    if (clip_depth <= depth)
    {
        clip_depth = depth + 1;
    }
    struct raw_period *slot = &periods[tail % PERIODS];
    slot->epoch = epoch;
    slot->rate = rate;
    slot->format = format;
    clip_copy(slot->pcm, pcm, sample_hz[rate] * 2 / 25);
    __asm__ volatile ("" ::: "memory");
    written = tail + 1;
}

/* The same worker owns both socket paths. Check the live queue
   between chunks without reacting to an earlier peak in Stats. */
unsigned clip_pending(void)
{
    return written != consumed && clip_listening();
}

static void drain(void)
{
    static unsigned active;
    for (unsigned n = 0; n < 3 && consumed != written; ++n)
    {
        __asm__ volatile ("" ::: "memory");
        const struct raw_period *slot = &periods[consumed % PERIODS];
        if (slot->epoch == epoch && clip_listening())
        {
            /* The sender drains eight packets per pass. Do not turn a
               backlog of high-rate PCM into a second encoded backlog. */
            if ((sample_hz[slot->rate] << slot->format) * (n + 1) > 256000u)
            {
                break;
            }
            if (active != slot->epoch)
            {
                clip_wide(NULL, slot->rate, slot->format);
                active = slot->epoch;
            }
            clip_wide(slot->pcm, slot->rate, slot->format);
        }
        __asm__ volatile ("" ::: "memory");
        ++consumed;
    }
}

/* The HTTP thread is the sole producer of new listeners. Only the worker
   sends media or closes a published socket. The DSP thread never does I/O
   on the network, even when the browser stops reading. */
extern int cs_close(int);
extern int cs_socketcall(int, const unsigned *);
struct listener
{
    volatile unsigned live;
    int fd;
    unsigned next, offset, last;
    uint8_t pad; /* Align the payload after its 31-byte wire header. */
    uint8_t packet[687];
};
static struct listener clients[CLIENTS];
static struct listener *pending;
volatile unsigned clip_sent, clip_skipped, clip_stalls;

unsigned clip_listening(void)
{
    unsigned n = 0;
    for (unsigned i = 0; i < CLIENTS; ++i)
    {
        n += clients[i].live;
    }
    return n;
}

int clip_header(int fd, const void *header, unsigned size)
{
    static const char audio[] =
        "HTTP/1.0 200 OK\r\nContent-Type: application/octet-stream\r\n"
        "Cache-Control: no-store\r\nConnection: close\r\n\r\n";
    static const char busy[] =
        "HTTP/1.0 503 Busy\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
    const char *p = stock_field("cs_pcm");
    pending = NULL;
    if (!p || p[0] != '1' || p[1])
    {
        stock_header(fd, header, size);
        return 0;
    }
    for (unsigned i = 0; i < CLIENTS; ++i)
    {
        struct listener *c = &clients[i];
        if (c->live)
        {
            continue;
        }
        if (stock_header(fd, audio, sizeof(audio)-1) < 0)
        {
            return -1;
        }
        c->fd = fd;
        pending = c;
        return 1;
    }
    stock_header(fd, busy, sizeof(busy)-1);
    return -1;
}

int clip_transfer(int fd)
{
    struct listener *c = pending;
    pending = NULL;
    if (!c || c->fd != fd)
    {
        return 2;
    }
    if (!clip_listening())
    {
        ++epoch;
    }
    c->offset = 0;
    c->next = serial;
    c->last = local_ms();
    __asm__ volatile ("" ::: "memory");
    c->live = 1;
    return 3;
}

/* Four 164-byte blocks per private packet. Keep the wire layout accepted
   by both browser decoders and the HTTPS relay, without any JPEG packets.
   An incomplete write always finishes from the private copy. */
static int prepare(struct listener *c)
{
    static const uint8_t header[31] =
    {
        130, 0, 0, 16, 125, [13] = 130, [22] = 8, 144, 2
    };
    unsigned end = serial, available = end - c->next;
    unsigned kept = ready;
    if (available > kept)
    {
        clip_skipped += available - kept;
        c->next = end - kept;
        available = kept;
    }
    if (available < 4)
    {
        return 0;
    }
    memcpy(c->packet, header, sizeof(header));
    for (unsigned k = 0; k < 4; ++k)
    {
        clip_copy(c->packet + 31 + k * BLOCK, recent[(c->next+k) % HISTORY], BLOCK);
    }
    __asm__ volatile ("" ::: "memory");
    if (serial - c->next > ready)
    {
        return 0;
    }
    c->next += 4;
    return 1;
}

static int send_audio(struct listener *c, unsigned ms)
{
    /* Even 48 kHz PCM16 only needs six packets per 40 ms period. Bound
       catch-up work and never wait for TCP space on a slow connection. */
    for (unsigned tries = 0; tries < 8; ++tries)
    {
        if (!c->offset && !prepare(c))
        {
            break;
        }
        unsigned left = sizeof(c->packet) - c->offset;
        unsigned args[] =
        {
            c->fd, (unsigned)(c->packet + c->offset), left, 0x4040 /* NOSIGNAL | DONTWAIT */
        };
        int n = cs_socketcall(9, args);
        if (n == -11 || n == -4)
        {
            if (!c->offset)
            {
                c->next -= 4;
            }
            ++clip_stalls;
            break;
        }
        if (n <= 0 || (unsigned)n > left)
        {
            return -1;
        }
        c->last = ms;
        c->offset += n;
        if (c->offset == sizeof(c->packet))
        {
            c->offset = 0;
            ++clip_sent;
        }
    }
    return (int32_t)(ms - c->last) > 5000 ? -1 : 0;
}

/* The capture thread can fill the eight-slot queue while the worker
   sleeps. Spend at most one extra batch per wake, and only if the
   connection is draining. Preserve the normal backpressure limits. */
static void send_batch(unsigned ms)
{
    drain();
    for (unsigned i = 0; i < CLIENTS; ++i)
    {
        struct listener *c = &clients[i];
        if (c->live)
        {
            __asm__ volatile ("" ::: "memory");
            if (send_audio(c, ms))
            {
                cs_close(c->fd);
                __asm__ volatile ("" ::: "memory");
                c->live = 0;
            }
        }
    }
}

void clip_pump(unsigned ms)
{
    unsigned stalls = clip_stalls;
    send_batch(ms);
    if (written - consumed >= 2 && stalls == clip_stalls && clip_listening())
    {
        send_batch(ms);
    }
}
