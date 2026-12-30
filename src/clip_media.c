/* Single writer. A bounded JPEG ring plus 7.68 seconds of native PCM.
   Timestamps are milliseconds relative to the stream, never calendar dates. */
#include "clip.h"
#include "clip_header.inc"

enum
{
    POOL = 880 * 1024, PREFIX = 24, VIDEOS = 192, SOUNDS = 192, PERIOD = 40
};
struct frame
{
    unsigned time, offset, bytes;
};
static struct frame frames[VIDEOS];
/* Extend the ring by one reservation so a wrapping frame stays contiguous.
   Its wrapped bytes still count against capacity at the start of the ring. */
static uint8_t pool[POOL + PREFIX + FRAME_LIMIT] __attribute__((aligned(4)));
static uint8_t sound[SOUNDS][PCM_MAX];
uint8_t *volatile frame_data;
static unsigned width, height, error;
static unsigned first, count, tail, occupied, samples, clock_base;
static unsigned start, end, video, audio, trigger, latest, pending, active, closing;
/* Keep PCM at the same aligned offset as JPEGs despite the 23-byte
   MKV header. The extra byte is private and never sent. */
static uint8_t staging[PCM_MAX + PREFIX] __attribute__((aligned(4)));
static uint8_t *const small = staging + PREFIX - 23;
static uint8_t *output;
static unsigned sent, total, pictures, sounds;
unsigned accepted;

static unsigned be16(const uint8_t *p)
{
    return p[0] * 256 + p[1];
}

static void big(uint8_t *p, unsigned x)
{
    p[0] = x >> 24;
    p[1] = x >> 16;
    p[2] = x >> 8;
    p[3] = x;
}

void capture_reset(void)
{
    first = count = tail = occupied = samples = 0;
    width = height = error = 0;
    active = closing = pending = total = sent = 0;
    frame_data = pool + PREFIX;
    clock_base = now;
}

static int dimensions(const uint8_t *jpeg, unsigned size)
{
    for (unsigned i = 2; i + 9 < size && jpeg[i] == 255;)
    {
        unsigned marker = jpeg[i+1], n = be16(jpeg+i+2);
        if (n < 2 || n > size - i - 2)
        {
            break;
        }
        if ((marker == 192 || marker == 194) && n >= 8)
        {
            unsigned h = be16(jpeg+i+5), w = be16(jpeg+i+7);
            if ((w != 160 && w != 320 && w != 640) || h * 4 != w * 3)
            {
                break;
            }
            if (width && w != width)
            {
                error = STREAM_ERROR;
                return 0;
            }
            width = w;
            height = h;
            return 1;
        }
        i += 2 + n;
    }
    return 0;
}

static unsigned span(unsigned bytes)
{
    return (PREFIX + bytes + 3) & ~3u;
}

/* The worker alone owns the indices. Publish storage only once the whole
   reservation is free. The producer fills it and publishes frame_ready. */
static void reserve_frame(void)
{
    while (first + VIDEOS == count || POOL - occupied < span(FRAME_LIMIT))
    {
        if (active && !closing && video <= first)
        {
            return;
        }
        occupied -= span(frames[first++ % VIDEOS].bytes);
    }
    frame_data = pool + tail + PREFIX;
}

void feed_jpeg(unsigned size, unsigned stamp)
{
    unsigned t = stamp - clock_base;
    const uint8_t *jpeg = frame_data;
    /* A driver may round the read length to a word. Retain the exact JPEG,
       never bytes after its end marker. Reject genuinely truncated reads. */
    if (size >= 12 && size <= FRAME_LIMIT && !(size & 3))
    {
        unsigned limit = size - 3;
        while (size > limit && be16(jpeg + size - 2) != 0xffd9)
        {
            --size;
        }
    }
    if (!samples || (int32_t)t < 0 || size < 12 || size > FRAME_LIMIT || be16(jpeg) != 0xffd8 ||
        be16(jpeg + size - 2) != 0xffd9 || !dimensions(jpeg, size))
    {
        return;
    }
    if (count && t <= frames[(count-1) % VIDEOS].time)
    {
        return;
    }
    ++accepted;
    frame_data = NULL;
    frames[count++ % VIDEOS] = (struct frame){t, tail, size};
    tail = (tail + span(size)) % POOL;
    occupied += span(size);
    reserve_frame();
}

void feed_pcm(const uint8_t *p)
{
    if (!samples)
    {
        clock_base = now - PERIOD;
    }
    int32_t drift = now - clock_base - (samples + 1) * PERIOD;
    if (drift > 40 || drift < -40)
    {
        clock_base += drift > 0 ? 1 : -1;
    }
    if (active && !closing && samples * PERIOD >= audio + SOUNDS * PERIOD)
    {
        error = OVERFLOW;
        return;
    }
    clip_copy(sound[samples++ % SOUNDS], p, sample_hz[job.rate] * 2 / 25);
}

static void cluster(unsigned track, unsigned ts, unsigned n)
{
    // One timestamped SimpleBlock per finite Cluster. Four-byte EBML sizes.
    big(output, 0x1f43b675);
    big(output + 4, 0x10000000 + 15 + n);
    output[8] = 0xe7;
    output[9] = 0x84;
    big(output + 10, ts - start);
    output[14] = 0xa3;
    big(output + 15, 0x10000000 + 4 + n);
    big(output + 19, ((128u + track) << 24) | 128);
    sent = 0;
    total = 23 + n;
}

static int begin(unsigned t, unsigned until)
{
    if (first == count || t < frames[first % VIDEOS].time ||
        t / PERIOD + SOUNDS < samples)
    {
        return OVERFLOW;
    }
    video = first;
    while (video + 1 < count && frames[(video+1) % VIDEOS].time <= t)
    {
        ++video;
    }
    /* Continuous files share a timeline. A JPEG strictly before the
       cut belongs to the previous file, even at a low selected rate. */
    if (job.mode == 2 && frames[video % VIDEOS].time < t && clip_record_rate())
    {
        ++video;
    }
    start = audio = t;
    end = until;
    output = small;
    total = sizeof(mkv_header);
    sent = pictures = sounds = closing = 0;
    memcpy(output, mkv_header, total);
    static const unsigned rate_bits[] = {0x45fa0000, 0x467a0000, 0x462c4400, 0x46ac4400, 0x46bb8000, 0x46fa0000, 0x472c4400, 0x473b8000};
    big(output + RATE_AT, rate_bits[job.rate]);
    output[DEPTH_AT] = job.byte_pcm ? 8 : 16;
    output[WIDTH_AT] = width >> 8;
    output[WIDTH_AT+1] = width;
    output[HEIGHT_AT] = height >> 8;
    output[HEIGHT_AT+1] = height;
    active = 1;
    report(SENDING);
    return ftp_start() ? FTP_ERROR : 0;
}

void alarm_event(void)
{
    if (!samples)
    {
        return;
    }
    unsigned t = now - clock_base;
    if (active && !closing && t < end)
    {
        if (t + job.duration > end)
        {
            end = t + job.duration;
        }
        return;
    }
    /* Preserve a new detection during the last writes and FTP rename. */
    if (!pending)
    {
        trigger = t;
        pending = 1;
    }
    latest = t;
}

static int begin_motion(void)
{
    unsigned oldest = frames[first % VIDEOS].time;
    unsigned from = trigger > PRE ? trigger - PRE : 0;
    /* Once the pool wraps at an explicit rate, leave room for JPEGs
       arriving during the FTP handshake. Preserve short histories and
       never advance the start past a pending trigger. */
    if (first && from < oldest + 160 && trigger > oldest + 300 && clip_record_rate())
    {
        from = oldest + 160;
    }
    if (from < oldest)
    {
        from = oldest;
    }
    pending = 0;
    if (from >= latest + job.duration)
    {
        return OVERFLOW;
    }
    return begin(from, latest + job.duration);
}

static int next_block(void)
{
    unsigned vt = video < count ? frames[video % VIDEOS].time : ~0u;
    if (vt < end && vt <= audio)
    {
        struct frame f = frames[video % VIDEOS];
        /* Leave the JPEG aligned. Only the preceding MKV header is new. */
        output = pool + f.offset + PREFIX - 23;
        cluster(1, vt < start ? start : vt, f.bytes);
        ++pictures;
        return 1;
    }
    if (audio >= end)
    {
        return -1;
    }
    unsigned index = audio / PERIOD, offset = audio % PERIOD;
    if (index >= samples || audio >= now - clock_base)
    {
        return 0;
    }
    unsigned ms = PERIOD - offset;
    if (ms > end - audio)
    {
        ms = end - audio;
    }
    output = small;
    unsigned hz = sample_hz[job.rate];
    unsigned begin = offset * hz / 1000;
    unsigned bytes = ((offset + ms) * hz / 1000 - begin) * 2;
    const uint8_t *pcm = sound[index % SOUNDS] + 2 * begin;
    if (job.byte_pcm)
    {
        bytes /= 2;
        for (unsigned i = 0; i < bytes; ++i)
        {
            output[23+i] = pcm[2*i+1] ^ 128;
        }
    }
    else
    {
        clip_copy(output + 23, pcm, bytes);
    }
    cluster(2, audio, bytes);
    audio += ms;
    ++sounds;
    return 1;
}

int record_step(void)
{
    unsigned t = now - clock_base;
    if (error)
    {
        return error;
    }
    if (!frame_data)
    {
        reserve_frame();
    }
    // Restart before unsigned stream-relative offsets can wrap.
    if (t > 4200000000u)
    {
        return STREAM_ERROR;
    }
    if (t > 4000 && !samples)
    {
        return NO_AUDIO;
    }
    if (t > 4000 && (!count || (int32_t)(t - frames[(count-1) % VIDEOS].time) > 2500 ||
        (int32_t)(t - samples * PERIOD) > 900 || (int32_t)(samples * PERIOD - t) > 900))
    {
        return STREAM_ERROR;
    }
    if (!active)
    {
        if (!count || !samples)
        {
            return 0;
        }
        if (job.mode == 2)
        {
            unsigned v = frames[first % VIDEOS].time;
            return begin(v, v + job.duration);
        }
        /* At a selected VGA rate the JPEG pool can fill in under four
           seconds. Once it wraps, no longer history can be collected. */
        if (status_code == WARMING && !first && t < frames[first % VIDEOS].time + PRE)
        {
            return 0;
        }
        report(ARMED);
        return pending ? begin_motion() : 0;
    }
    int stage = ftp_step();
    if (stage < 0)
    {
        return FTP_ERROR;
    }
    if (stage == 2)
    {
        active = 0;
        unsigned duration = end - start;
        while (pictures > 429496)
        {
            pictures >>= 1;
            duration >>= 1;
        }
        last_rate = pictures * 10000u / duration;
        ++clips_saved;
        if (pending)
        {
            return begin_motion();
        }
        if (job.mode == 2)
        {
            pending = 0;
            return begin(end, end + job.duration);
        }
        report(ARMED);
        return 0;
    }
    if (stage == 1)
    {
        unsigned serviced = 0;
        for (int i = 0; i < 10; ++i)
        {
            /* Do not let a pre-roll burst occupy the live encoder for
               ten consecutive writes. One bounded catch-up per pass. */
            if (i && clip_pending())
            {
                if (serviced)
                {
                    break;
                }
                clip_pump(local_ms());
                serviced = 1;
            }
            if (sent == total)
            {
                int ready = next_block();
                if (!ready)
                {
                    break;
                }
                if (ready < 0)
                {
                    if (!pictures || !sounds)
                    {
                        return STREAM_ERROR;
                    }
                    closing = 1;
                    ftp_finish();
                    break;
                }
            }
            int n = ftp_write(output + sent, total - sent);
            if (n < 0)
            {
                return FTP_ERROR;
            }
            if (!n)
            {
                break;
            }
            sent += n;
            if (sent == total && output != small)
            {
                /* A short write keeps this entry pinned until its last byte. */
                ++video;
                output = small;
            }
        }
    }
    return 0;
}
