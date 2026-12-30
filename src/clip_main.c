/* W90N745 17.22.2.41 native recorder. The existing administrator-only FTP
   handler owns all persistent writes. Media producers never wait for FTP. */
#include "clip.h"
extern int cs_poll(void *, unsigned, int);
extern int stock_start_thread(void *, void *, void *(*)(void *), void *);
extern int stock_camera_read(int, void *, unsigned);
extern void stock_video_message(unsigned *);
struct alarm_picture
{
    unsigned sequence, size;
    const uint8_t *jpeg;
};
extern int stock_snapshot(int, struct alarm_picture *);
extern void stock_analyse(const uint8_t *, unsigned);
extern int stock_compare(unsigned);
extern void stock_reset_detector(void);
extern unsigned stock_ticks(void);
extern volatile unsigned *const clip_gates;
extern int stock_format(char *, const char *, ...);
extern const char *stock_field(const char *);
extern int stock_save(void);
extern volatile uint8_t *const config_ref;
/* Placeholder only. All bindings point into the original body after
   linking. The isolated ARM fixture also provides that complete layout. */
unsigned test_config;

enum
{
    FTP_HOST = 0x40f, FTP_PORT = 0x450, FTP_USER = 0x452, FTP_PASS = 0x493,
    FTP_MODE = 0x4d4, FTP_DIR = 0x4d5, MOTION = 731,
#ifdef CNM_CLIP
    /* CNM exposes its full 64-byte snapshot filename. Use only the blank
       tail after the server string. The MKV destination is LAN IPv4. */
    NAME = FTP_HOST,
#else
    NAME = 0x1008,
#endif
    SLOT = NAME + 60, MIC_SLOTS = 16
};

uint32_t now;
struct clip_job job;
volatile unsigned capture_enabled, frame_ready, frame_time, mic_total;
volatile unsigned status_code = STARTING, events, clips_saved, last_rate, alarm_latched;
uint8_t mic_data[MIC_SLOTS][PCM_MAX];
/* Preserve the original 8/16 kHz codes. The three rate bits extend the
   tag from C53 to C56. Bits 22..23 of the offset encode PCM mode. The 4353 tag still means 100%, 8 kHz. */
const unsigned sample_hz[8] = {8000,16000,11025,22050,24000,32000,44100,48000};
static volatile unsigned preview, wide_input, mixer_error, supported = 1;
static unsigned hardware, usb, used, frames, since, measured, verified;
static volatile unsigned stream_mode;
static unsigned boot_rate;
static volatile unsigned live_hz, bad_space, muted_banks, spacing, priority_state;
static volatile unsigned jpeg_count, jpeg_bytes, multipart_count, fps10, kbps, mjpeg10, qmax;
static unsigned periods_seen, generation;
#ifdef CNM_CLIP
static volatile unsigned media_span, wall_span;
#else
enum { BANK_BYTES = 640 };
static unsigned remaining, cursor, dac_used, playback_due;
static uint8_t speaker[PCM_MAX + 2 * BANK_BYTES] __attribute__((aligned(4)));
static volatile unsigned talk_frames, talk_signal, dac_bytes, talk_drop;
static unsigned prepared, previous_period, longest;
static volatile unsigned rr_state, peak_ms, sliced;
static uint8_t bank[BANK_BYTES] __attribute__((aligned(4)));
static unsigned bank_used, bank_filled, first_bank;
static unsigned last_irq;
static int last_pcm;
static volatile unsigned gaps;
static unsigned span_bank, span_ms, good_ms, good_banks, good_count, good_since;
static volatile unsigned banks, short_reads, timeouts, check_ms, check_banks;
#endif
static uint8_t native_pcm[PCM_MAX];
static volatile unsigned rejected;
extern volatile unsigned *const clip_input_type;
static volatile unsigned next_frame, last_target;
static unsigned credit, last_stamp;
static unsigned mic_read, retry_at, running;
static volatile unsigned writing;
static unsigned worker_handle;
static volatile unsigned incoming, source_rate, accepted_rate, signal;
static unsigned measured_at, baseline, audible;
extern unsigned accepted;

static void barrier(void)
{
    /* Single-core ARM7. Keep payload writes before the ready word. */
    __asm__ volatile ("" ::: "memory");
}

void report(unsigned code)
{
    status_code = code;
}

static int valid(unsigned value)
{
    unsigned seconds = value & 1023;
    return value < 4096 && seconds >= 5 && seconds <= 600;
}

/* The final bytes of the stock 65-byte setting are available only after
   a NUL. Never replace a custom name or an unknown, non-zero tail. */
static unsigned options(void)
{
    volatile uint8_t *c = config_ref;
    unsigned i = NAME;
    while (i < SLOT && c[i])
    {
        ++i;
    }
    if (i == SLOT || c[SLOT+4])
    {
        return 65535;
    }
    unsigned v = c[SLOT] | c[SLOT+1] << 8;
    unsigned tag = c[SLOT+2] | c[SLOT+3] << 8;
    if (!v && !tag)
    {
        return 30 | (100u << 12);
    }
    if (tag == 0x4353 && valid(v))
    {
        return v | (100u << 12);
    }
    unsigned word = v | tag << 16;
    if ((word >> 20) >= 0xc53 && (word >> 20) <= 0xc5e && ((word >> 12) & 127) <= 100 && valid(v & 4095))
    {
        return word - 0xc5300000u;
    }
    return 65535;
}

static unsigned setting(void)
{
    unsigned value = options();
    return value == 65535 ? value : value & 4095;
}

static unsigned audio_choice(void)
{
    unsigned word = options();
    return word == 65535 ? 100 : word >> 12;
}

static unsigned mic_percent(void)
{
    unsigned live = preview;
    return live ? live - 1 : audio_choice() & 127;
}

static unsigned number(const char *p)
{
    unsigned n = 0;
    if (!p || !*p)
    {
        return 65535;
    }
    for (unsigned i = 0; *p; ++i)
    {
        if (i >= 4 || *p < '0' || *p > '9')
        {
            return 65535;
        }
        n = 10 * n + *p++ - '0';
    }
    return n;
}

int clip_save(void)
{
    const char *rate = stock_field("cs_vga");
    if (rate)
    {
        clip_set_rate(number(rate));
        return 0;
    }
    const char *live = stock_field("cs_live");
    if (live)
    {
        unsigned level = number(live);
        if (level <= 100)
        {
            preview = level + 1;
        }
        /* A live slider event must never cause NOR programming. */
        return 0;
    }
    const char *p = stock_field("cs_clip");
    unsigned value = p ? number(p) : setting();
    const char *a = stock_field("cs_audio");
    unsigned audio = a ? number(a) : audio_choice();
    if ((p || a) && setting() != 65535 && valid(value) && audio < 3072 &&
        (audio & 127) <= 100 && ((audio >> 7) == (audio_choice() >> 7) ||
        (supported & (1u << ((audio >> 7) & 7)))))
    {
        unsigned word = (audio == 100 ? 0x43530000u : 0xc5300000u + (audio << 12)) | value;
        writing = 1;
        volatile uint8_t *c = config_ref;
        for (unsigned i = 0; i < 4; ++i)
        {
            c[SLOT+i] = word >> (i * 8);
        }
        if (a)
        {
            preview = 0;
        }
    }
    int result = stock_save();
    writing = 0;
    return result;
}

int clip_status(char *out, const char *format, unsigned alarm)
{
    int n = stock_format(out, format, alarm);
    n += stock_format(out+n, "var cs_rec=%u,cs_state=%u,cs_events=%u,cs_files=%u,cs_rate=%u;\n",
                            setting(), status_code, events, clips_saved, last_rate);
    n += stock_format(out+n, "var cs_in=%u,cs_buf=%u,cs_mic=%u;\nvar cs_follow=1;\n",
                            source_rate, accepted_rate, signal);
    n += stock_format(out+n, "var cs_rates=%u,cs_hz=%u,cs_failed=%u;\n",
                      supported, sample_hz[wide_input], rejected);
    n += stock_format(out+n, "var cs_pcm_mode=%u,cs_device=%u,cs_measured=%u,cs_pending=%u;\n",
                      stream_mode, sample_hz[hardware], measured,
                      (audio_choice() >> 7) != (boot_rate | stream_mode << 3));
#ifdef CNM_CLIP
    n += stock_format(out+n, "var cs_usbclock=%u,cs_spanms=%u,cs_wallms=%u,cs_usbwakes=%u;\n",
                      clip_usb_clock, media_span, wall_span, clip_usb_wakes);
#else
    n += stock_format(out+n, "var cs_banks=%u,cs_window=%u,cs_ms=%u,cs_short=%u,cs_wait=%u;\n",
                      banks, check_banks, check_ms, short_reads, timeouts);
    n += stock_format(out+n, "var cs_rr=%u,cs_maxms=%u,cs_sliced=%u,cs_gap=%u;\n",
                      rr_state, peak_ms, sliced, gaps);
    n += stock_format(out+n, "var cs_talk=%u,cs_voice=%u,cs_dac=%u,cs_drop=%u;\n",
                      talk_frames, talk_signal, dac_bytes, talk_drop);
#endif
    n += stock_format(out+n, "var cs_input=%u,cs_invalid=%u,cs_muted=%u,cs_overrun=%u;\n",
                      live_hz, bad_space, muted_banks, clip_overrun);
    n += stock_format(out+n, "var cs_pace=%u,cs_priority=%u;\n", spacing, priority_state);
    n += stock_format(out+n, "var cs_fps10=%u,cs_kbps=%u,cs_mjpeg10=%u,cs_qmax=%u;\n",
                      fps10, kbps, mjpeg10, qmax);
    n += stock_format(out+n, "var cs_listeners=%u,cs_sent=%u,cs_skipped=%u,cs_stalls=%u;\n",
                      clip_listening(), clip_sent, clip_skipped, clip_stalls);
    n += clip_rate_status(out + n);
    return n + stock_format(out+n, "var cs_gain=%u,cs_audio=%u,cs_wide=%u,cs_soft=%u;\n",
                            mic_percent(), audio_choice(), !!(supported & 2), mixer_error);
}

static int copy_field(char *dst, unsigned offset)
{
    for (unsigned i = 0; i <= 64; ++i)
    {
        unsigned b = config_ref[offset+i];
        if (!b)
        {
            dst[i] = 0;
            return 0;
        }
        if (b < 32 || b > 126 || i == 64)
        {
            break;
        }
        dst[i] = b;
    }
    return -1;
}

static int settings(struct destination *dst)
{
    char address[65];
    if (copy_field(address, FTP_HOST) || copy_field(dst->user, FTP_USER) ||
        copy_field(dst->pass, FTP_PASS) || copy_field(dst->dir, FTP_DIR))
    {
        return -1;
    }
    dst->port = config_ref[FTP_PORT] | config_ref[FTP_PORT+1] << 8;
    dst->passive = config_ref[FTP_MODE];
    if (!dst->port || dst->passive > 1 || !dst->user[0])
    {
        return -1;
    }
    const char *p = address;
    for (unsigned i = 0; i < 4; ++i)
    {
        unsigned v = 0;
        if (*p < '0' || *p > '9')
        {
            return -1;
        }
        while (*p >= '0' && *p <= '9')
        {
            v = v*10 + *p++ - '0';
            if (v > 255)
            {
                return -1;
            }
        }
        if (*p++ != (i == 3 ? 0 : '.'))
        {
            return -1;
        }
        dst->ip[i] = v;
    }
    const uint8_t *a = dst->ip;
    return !(a[0] == 10 || (a[0] == 172 && (a[1] & 240) == 16) ||
             (a[0] == 192 && a[1] == 168));
}

/* Only the stock audio thread touches the mixer. Respect its listener and
   sound-alarm demand, including changes made while recording. */
extern int stock_mixer(int, unsigned, unsigned *);
#define MIC_GAIN 0xc0044d07u
static int mixer_fd = -1;
static unsigned requested, applied;

static unsigned gain(void)
{
    return requested || capture_enabled || clip_listening() ? mic_percent() * 257 : 0;
}

static int apply_gain(void)
{
    unsigned target = gain();
    unsigned level = target;
    int result = stock_mixer(mixer_fd, MIC_GAIN, &level);
    applied = target;
    mixer_error = result < 0;
    return result;
}

int clip_mixer(int fd, unsigned request, unsigned *value)
{
#ifndef CNM_CLIP
    /* Body 0x132e4. dsp0 counts four ticks per 320 input samples,
       but Talk timestamps always use 10 ms ticks, even at 44.1 kHz. */
    if (request == ~0u && hardware && !usb && *clip_input_type == 2)
    {
        *value = stock_ticks();
        return 0;
    }
#endif
    if (request != MIC_GAIN)
    {
        return stock_mixer(fd, request, value);
    }
    mixer_fd = fd;
    requested = *value;
    return apply_gain();
}

int clip_speed(int fd, unsigned request, unsigned *value)
{
    if (request != 0xc0045002u)
    {
        return stock_mixer(fd, request, value);
    }
    unsigned choice = audio_choice();
    unsigned original = *value, id = (choice >> 7) & 7;
    boot_rate = id;
    stream_mode = choice >> 10;
    measured = verified = 0;
    live_hz = bad_space = muted_banks = spacing = 0;
    ++generation;
#ifndef CNM_CLIP
    remaining = cursor = dac_used = playback_due = 0;
    last_irq = gaps = 0;
    prepared = previous_period = longest = peak_ms = rr_state = 0;
    bank_used = bank_filled = 0;
    banks = short_reads = timeouts = check_ms = check_banks = 0;
    good_count = good_ms = good_banks = 0;
#endif
    hardware = wide_input = used = frames = rejected = 0;
    supported = 1;
    usb = *clip_input_type == 3;
    unsigned mask = usb ? 131 : 1;
#ifndef CNM_CLIP
    if (!usb && original == 8000)
    {
        mask = 255;
    }
#endif
    unsigned base = usb ? 1 : 0;
    if (!(mask & (1u << id)) || (usb && !id))
    {
        id = base;
    }
    for (;;)
    {
        *value = id ? sample_hz[id] : original;
        int rc = stock_mixer(fd, request, value);
        if (rc >= 0 && *value == sample_hz[id])
        {
            hardware = id;
            supported = usb ? 1 : mask;
            return rc;
        }
        rejected = 1;
        if (id == base)
        {
            if (usb && original != 16000)
            {
                *value = original;
                return stock_mixer(fd, request, value);
            }
            return rc;
        }
        id = base;
    }
}

extern void clip_wide(const uint8_t *, unsigned, unsigned);

/* Only the legacy interface is decimated. Keep unmodified hardware
   samples in the recorder and matched browser streams. */
static void reduce(uint8_t *dst, unsigned bytes, const uint8_t *src, unsigned length)
{
    unsigned stride = 0, phase = 0;
    /* Hoist the integer part of the ratio out of the sample loop.
       The remainder is always less than one input step. */
    while (length >= bytes)
    {
        length -= bytes;
        stride += 2;
    }
    for (unsigned i = 0; i < bytes; i += 2)
    {
        dst[i] = src[0];
        dst[i+1] = src[1];
        phase += length;
        src += stride;
        if (phase >= bytes)
        {
            phase -= bytes;
            src += 2;
        }
    }
}

#ifndef CNM_CLIP
extern int stock_camera_write(int, const void *, unsigned);

extern int cs_ioctl(int, unsigned, void *);

/* The DMA interrupt can invalidate the previous bank while the kernel
   copies it. A poll hit alone does not guarantee valid read offsets.
   GETISPACE reads 1280 minus both offsets (linux.bin 0x6f724). */
static int input_space(int fd)
{
    struct
    {
        int fragments, total, size, bytes;
    } space;
    if (cs_ioctl(fd, 0x8010500du, &space) < 0 ||
        space.total != 2 || space.size != BANK_BYTES)
    {
        return -1;
    }
    return space.bytes;
}

/* Look for a run of large, rapid sign reversals in a 32-sample group.
   A loud but continuous waveform can still use the full signed range. */
static int burst(const uint8_t *p)
{
    for (unsigned start = 0; start < BANK_BYTES; start += 64)
    {
        int last = 0;
        unsigned jumps = 0;
        for (unsigned i = start; i < start + 64; i += 2)
        {
            int sample = (int16_t)(p[i] | p[i+1] << 8);
            int diff = sample - last;
            if ((last ^ sample) < 0 && (diff > 20000 || diff < -20000))
            {
                ++jumps;
            }
            last = sample;
        }
        if (jumps >= 10)
        {
            return 1;
        }
    }
    return 0;
}

static int read_bank(int fd, uint8_t *dst)
{
    /* Native type 2 opens /dev/dsp0, type 1 follows /dev/dsp to dsp1. */
    unsigned guarded = *clip_input_type == 2;
    int space = guarded ? input_space(fd) : BANK_BYTES;
    if (space != BANK_BYTES && space != BANK_BYTES * 2)
    {
        /* An offset outside the two banks can leave poll readable until
           the next IRQ. Yield rather than spinning at elevated priority. */
        ++bad_space;
        cs_poll(0, 0, 1);
        return -2;
    }
    /* dsp0 ioctl -1 is the ADC interrupt counter (four ticks per
       completed bank). Compare only isolated, successful full reads.
       Do not infer loss from scheduler timing or the waveform. */
    unsigned irq = 0, prior = last_irq;
    last_irq = 0;
    if (guarded && hardware && capture_enabled && space == BANK_BYTES &&
        cs_ioctl(fd, ~0u, &irq) < 0)
    {
        irq = 0;
    }
    if (stock_camera_read(fd, dst, BANK_BYTES) != BANK_BYTES)
    {
        ++short_reads;
        return -1;
    }
    space = guarded ? input_space(fd) : 0;
    if (space != 0 && space != BANK_BYTES)
    {
        ++bad_space;
        memset(dst, 0, BANK_BYTES);
    }
    else if (guarded && burst(dst))
    {
        ++muted_banks;
        memset(dst, 0, BANK_BYTES);
    }
    else if (irq && !space)
    {
        /* A bank discarded by the driver leaves a hard splice. Blend
           from the last good sample for 31 samples without changing
           the sample count or touching intact bank boundaries. */
        int16_t *pcm = (int16_t *)dst;
        unsigned delta = irq - prior;
        if (prior && delta >= 8 && delta <= 64 && !(delta & 3))
        {
            gaps += delta / 4 - 1;
            for (int i = 1; i < 32; ++i)
            {
                pcm[i-1] = (last_pcm * (32-i) + pcm[i-1] * i) >> 5;
            }
        }
        last_pcm = pcm[BANK_BYTES / 2 - 1];
        last_irq = irq;
    }
    ++banks;
    return 0;
}

#endif

extern int clip_priority(int);
extern int stock_grab(void *);

/* Leave the normal scheduler in control. Only the thread draining the
   small capture banks gets a nice adjustment while audio is needed. */
static void input_load(unsigned active)
{
    static unsigned prior;
    if (active != prior)
    {
        priority_state = clip_priority(active ? -8 : 0) ? 2 : active;
        prior = active;
    }
}

/* A successful native read delivers one 40 ms period. Count complete
   periods instead of partially consumed DMA banks, also on the USB path.
   All deltas tolerate counter wrap. Never charge a listener for idle time. */
static void monitor_input(unsigned hz, unsigned listening)
{
    static unsigned start, first, pictures, bytes, multi, prior, session, overrun;
    static unsigned stable, late;
    unsigned ms = local_ms();
    unsigned elapsed = ms - start;
    ++periods_seen;
    unsigned first_step = 70, step = 20, ceiling = 110;
#ifdef CNM_CLIP
    static unsigned prior_wall;
#else
    if (rr_state == 1)
    {
        first_step = 65;
        step = 15;
        ceiling = 80;
    }
    if (previous_period && ms - previous_period > longest)
    {
        longest = ms - previous_period;
    }
    previous_period = ms;
    if (prior != listening || session != generation || elapsed >= 5000)
    {
        peak_ms = longest = 0;
    }
    else if (elapsed >= 1500)
    {
        peak_ms = longest;
        longest = 0;
    }
#endif
    if (prior != listening || session != generation || elapsed >= 5000)
    {
        session = generation;
        prior = listening;
        late = stable = spacing = fps10 = kbps = mjpeg10 = live_hz = qmax = 0;
    }
    else if (elapsed < 1500)
    {
        return;
    }
    else
    {
        unsigned count = jpeg_count - pictures;
        fps10 = count * 10000u / elapsed;
        kbps = (jpeg_bytes - bytes) * 8u / elapsed;
        mjpeg10 = (multipart_count - multi) * 10000u / elapsed;
        live_hz = (periods_seen - first) * (hz * 40u) / elapsed;
        qmax = clip_depth;
        /* Fixed steps avoid counting the previous wait as new work.
           Ignore a single mildly late window. Respond immediately to a
           lost period from queue overflow or a deficit greater than 6%.
           Stop adding delay if video is already slow on its own. */
        if (!listening || !count)
        {
            late = stable = spacing = 0;
        }
        else if (spacing && fps10 < 80 && live_hz >= hz - hz / 50)
        {
            /* A late encoder with a healthy ADC should not keep
               holding back a stream already running below 8 fps. */
            spacing = late = stable = 0;
        }
        else if (live_hz < hz - hz / 50 || clip_overrun != overrun)
        {
            stable = 0;
            if (late)
            {
                /* Sustained loss at a faster VGA setting needs relief at
                   the sensor. Do not oscillate back up without user input. */
                clip_audio_limit();
            }
            if (late || live_hz < hz - hz * 6 / 100 || clip_overrun != overrun)
            {
                if (fps10 >= 84 && spacing < ceiling)
                {
                    spacing = spacing ? spacing + step : first_step;
                }
            }
            late = 1;
        }
        else
        {
            late = 0;
            if (spacing && ++stable >= 2)
            {
                spacing = spacing > first_step ? spacing - step : 0;
                stable = 1;
            }
        }
    }
#ifdef CNM_CLIP
    unsigned current_wall = clip_wall_ms();
    media_span = live_hz ? elapsed : 0;
    wall_span = live_hz ? current_wall - prior_wall : 0;
    prior_wall = current_wall;
#endif
    first = periods_seen;
    pictures = jpeg_count;
    bytes = jpeg_bytes;
    multi = multipart_count;
    overrun = clip_overrun;
    clip_depth = 0;
    start = ms;
}

/* One JPEG per eligible HTTP client, just after its multipart header. */
void *clip_multipart(void *dst, const void *src, unsigned size)
{
    ++multipart_count;
    return clip_copy(dst, src, size);
}

/* Camera body 0x13d7c or 0x14270. This runs before either JPEG mutex is held. */
int clip_grab(void *dst)
{
    static unsigned previous;
    unsigned interval = spacing;
    if (interval && (capture_enabled || clip_listening()))
    {
        unsigned elapsed = local_ms() - previous;
        /* The 100 Hz scheduler can round a poll up to the next tick.
           Leave the last fraction of a tick to the normal read path. */
        if (elapsed < interval - 8)
        {
            cs_poll(0, 0, interval - elapsed - 8);
        }
        previous = local_ms();
    }
    int n = stock_grab(dst);
    if (n > 0)
    {
        jpeg_bytes += n;
        ++jpeg_count;
    }
    return n;
}

#ifndef CNM_CLIP
struct capture_wait
{
    int fd;
    short events, returned;
};

/* dsp0 is opened in blocking mode. Poll before each complete bank
   and never cross its boundary. Carry fractional banks into the
   next period and retry short writes only while space is available. */
static void drain_speaker(int fd)
{
    for (unsigned tries = 0; tries < 24; ++tries)
    {
        unsigned part = BANK_BYTES - dac_used;
        if (remaining < part)
        {
            break;
        }
        struct capture_wait wait = {fd, 4, 0};
        if (cs_poll(&wait, 1, 0) <= 0 || !(wait.returned & 4))
        {
            break;
        }
        int n = stock_camera_write(fd, speaker + cursor, part);
        if (n <= 0 || (unsigned)n > part)
        {
            break;
        }
        dac_used = (unsigned)n == part ? 0 : dac_used + n;
        remaining -= n;
        cursor += n;
        dac_bytes += n;
    }
}

/* dsp0 alternates two 640-byte DMA banks. A read spanning banks can
   return just the last part's length (linux.bin 0x6ef18..0x6f01c).
   Finish each bank before reading the next. Only split in our own RAM. */
static int analogue_frame(int fd, unsigned length)
{
    unsigned reads = 0;
    while (used < length)
    {
        if (bank_used == bank_filled)
        {
            bank_used = bank_filled = 0;
            if (reads++)
            {
                /* The stock poll covered the first bank only. */
                struct
                {
                    int fd;
                    short events, returned;
                } wait = {fd, 1, 0};
                if (cs_poll(&wait, 1, 80) <= 0 || !(wait.returned & 1))
                {
                    ++timeouts;
                    return -1;
                }
            }
            int result = read_bank(fd, bank);
            if (result)
            {
                /* A failed readiness check consumed nothing. Preserve
                   complete banks. A short read can lose alignment. */
                if (result == -1)
                {
                    used = frames = 0;
                }
                return -1;
            }
            bank_filled = BANK_BYTES;
            if (remaining)
            {
                drain_speaker(fd);
            }
        }
        unsigned take = bank_filled - bank_used;
        if (take > length - used)
        {
            take = length - used;
        }
        clip_copy(native_pcm + used, bank + bank_used, take);
        used += take;
        bank_used += take;
    }
    used = 0;
    return 0;
}

extern int stock_mic_wait(struct capture_wait *, unsigned, int);
extern int stock_video_send(int, const uint8_t *, unsigned, unsigned);
extern int clip_getpolicy(void);
extern int clip_policy(int, const int *);

/* Only the type-2 capture thread calls this hook, at body 0x13678.
   At 44.1 kHz the next interrupt can discard an unread bank after
   7.26 ms. Get the first bank on the same wake as the initial poll.
   Drop RR before the caller can touch the mixer, codec or network. */
static int capture_ready(struct capture_wait *wait, unsigned count, int timeout)
{
    int one = 1, zero = 0;
    prepared = 0;
    if (count != 1 || !(wait->events & 1) || !hardware || usb ||
        *clip_input_type != 2 || rr_state >= 2 ||
        (verified && !capture_enabled && !clip_listening()))
    {
        return stock_mic_wait(wait, count, timeout);
    }
    if ((!rr_state && clip_getpolicy() != 0) || clip_policy(2, &one))
    {
        rr_state = 2;
        return stock_mic_wait(wait, count, timeout);
    }
    rr_state = 1;
    int result = stock_mic_wait(wait, count, timeout);
    if (result > 0 && (wait->returned & 1))
    {
        /* The next instruction sequence branches directly to clip_mic.
           Preserve its separate error result and never read twice. */
        prepared = analogue_frame(wait->fd, sample_hz[hardware] * 2 / 25) ? 2 : 1;
    }
    if (clip_policy(0, &zero) && clip_policy(0, &zero))
    {
        rr_state = 3;
    }
    return result;
}

/* Body 0x132f4 consumes at most one command per loop. Report the
   capture and playback events separately so a late ADC wake can
   catch up with two incoming packets. Only advertise space for one
   software period per capture, never per 640-byte DAC interrupt. */
int clip_wait(struct capture_wait *wait, unsigned count, int timeout)
{
    if (count != 1 || !hardware || usb || *clip_input_type != 2)
    {
        return capture_ready(wait, count, timeout);
    }
    if (wait->events != 5)
    {
        remaining = cursor = playback_due = 0;
        return capture_ready(wait, count, timeout);
    }
    if (playback_due)
    {
        playback_due = 0;
        wait->returned = 4;
        return 1;
    }
    wait->events = 1;
    int result = capture_ready(wait, count, timeout);
    wait->events = 5;
    playback_due = result > 0 && (wait->returned & 1);
    return result;
}

/* Body 0x1edcc. Bound the work in each individual socket call while
   the analogue input is in demand. The vendor retains its buffer, offset
   and select loop. A short send returns immediately to that loop. */
int clip_send(int fd, const uint8_t *data, unsigned size, unsigned flags)
{
    enum { SLICE = 2920 };
    if (size <= SLICE || !hardware || usb || *clip_input_type != 2 ||
        (!capture_enabled && !clip_listening()))
    {
        return stock_video_send(fd, data, size, flags);
    }
    ++sliced;
    unsigned done = 0;
    while (done < size)
    {
        unsigned part = size - done;
        if (part > SLICE)
        {
            part = SLICE;
        }
        int n = stock_video_send(fd, data + done, part, flags);
        if (n <= 0)
        {
            return done ? (int)done : n;
        }
        done += n;
        if ((unsigned)n < part)
        {
            break;
        }
    }
    return done;
}

static unsigned correct_rate(unsigned count, unsigned ms)
{
    unsigned target = sample_hz[hardware], tolerance = target / 40;
    unsigned rate = ms ? count * (BANK_BYTES / 2 * 1000u) / ms : 0;
    return rate >= target - tolerance && rate <= target + tolerance;
}

/* Keep the full four-second test. If JPEG load or a short bank interrupts
   it, allow four non-overlapping one-second measurements within eight
   seconds. Every accepted span must meet the same clock tolerance. */
static void check_clock(unsigned ms)
{
    if (!frames)
    {
        first_bank = span_bank = banks;
        span_ms = ms;
        return;
    }
    if (frames % 25)
    {
        return;
    }
    unsigned count = banks - span_bank, elapsed = ms - span_ms;
    if (good_count && ms - good_since > 8000)
    {
        good_count = good_ms = good_banks = 0;
    }
    if (correct_rate(count, elapsed))
    {
        if (!good_count)
        {
            good_since = span_ms;
        }
        good_ms += elapsed;
        good_banks += count;
        ++good_count;
    }
    span_ms = ms;
    span_bank = banks;
    if (frames == 100 || good_count == 4)
    {
        check_banks = banks - first_bank;
        check_ms = ms - since;
        if (good_count == 4)
        {
            check_banks = good_banks;
            check_ms = good_ms;
        }
        measured = check_ms ? check_banks * (BANK_BYTES / 2 * 1000u) / check_ms : 0;
        verified = correct_rate(check_banks, check_ms);
        rejected = !verified;
    }
}

/* The analogue DAC and ADC share the speed set at open. The Talk
   protocol always supplies 320 samples per 40 ms. Hold each speaker
   sample for its original duration. Never feed playback into capture. */
int clip_play(int fd, const uint8_t *data, unsigned size)
{
    if (!hardware || usb || *clip_input_type != 2 || size != BANK_BYTES)
    {
        return stock_camera_write(fd, data, size);
    }
    drain_speaker(fd);
    /* Keep at most two banks of carry. A stuck DAC cannot stall
       capture or build up an unbounded queue of stale speech. */
    if (remaining > 2 * BANK_BYTES)
    {
        ++talk_drop;
        remaining = 0;
    }
    for (unsigned i = 0; i < remaining; ++i)
    {
        speaker[i] = speaker[cursor + i];
    }
    cursor = 0;
    unsigned length = sample_hz[hardware] * 2 / 25;
    unsigned phase = 0, pos = 0, signal_seen = 0;
    for (unsigned i = 0; i < length; i += 2)
    {
        speaker[remaining++] = data[pos];
        speaker[remaining++] = data[pos+1];
        phase += size;
        if (phase >= length)
        {
            /* Absolute sample level of at least about -42 dBFS. */
            signal_seen |= data[pos+1] != 0 && data[pos+1] != 255;
            phase -= length;
            pos += 2;
        }
    }
    ++talk_frames;
    if (signal_seen)
    {
        ++talk_signal;
    }
    drain_speaker(fd);
    return size;
}
#endif

int clip_mic(int fd, uint8_t *data, unsigned size)
{
    static unsigned was_listening;
    unsigned listening = clip_listening();
    if (mixer_fd >= 0 && (gain() != applied || (listening && !was_listening)))
    {
        /* Reassert the saved gain on the first listener after idle, even
           when the stock mixer last reported the same value at startup. */
        apply_gain();
    }
    was_listening = listening;
#ifndef CNM_CLIP
    unsigned analogue = !usb && *clip_input_type == 2 && size == BANK_BYTES;
    if (size == 4 && hardware && !usb)
    {
        /* Stock timeout recovery at 0x13ab8 otherwise leaves dsp0 four
           bytes into a bank. Keep the caller's four-byte buffer intact. */
        used = frames = bank_used = bank_filled = 0;
        last_irq = 0;
        int n = stock_camera_read(fd, bank, BANK_BYTES);
        if (n != BANK_BYTES)
        {
            ++short_reads;
            return -1;
        }
        memcpy(data, bank, 4);
        return 4;
    }
#endif
    if (size != 640 && size != 1280)
    {
        return stock_camera_read(fd, data, size);
    }
    unsigned extra = hardware && (!usb || hardware != 1);
    /* Native USB 16 kHz has no extended clock test to complete. */
    input_load(!!(listening || capture_enabled || (extra && !verified)));
    unsigned length = extra ? sample_hz[hardware] * 2 / 25 : size;
    uint8_t *pcm = extra ? native_pcm : data;
    if (length < size)
    {
        return -1;
    }
#ifndef CNM_CLIP
    if (analogue && !extra)
    {
        if (read_bank(fd, data))
        {
            return -1;
        }
    }
    else if (extra && !usb)
    {
        unsigned cached = prepared;
        prepared = 0;
        if (cached ? cached != 1 : analogue_frame(fd, length))
        {
            return -1;
        }
    }
    else
#endif
    {
        do
        {
            unsigned part = length - used;
            if (part > size)
            {
                part = size;
            }
            int n = stock_camera_read(fd, pcm + used, part);
            if (n <= 0 || (unsigned)n > part)
            {
                return n;
            }
            if (!extra && (unsigned)n != size)
            {
                return n;
            }
            used += n;
        } while (used < length);
        used = 0;
    }
    unsigned level = mic_percent();
    if (!level || (mixer_error && level < 100))
    {
        for (unsigned i = 0; i < length; i += 2)
        {
            int sample = (int16_t)(pcm[i] | pcm[i+1] << 8);
            sample = sample * (int)level / 100;
            pcm[i] = sample;
            pcm[i+1] = sample >> 8;
        }
    }
    if (extra)
    {
        reduce(data, size, pcm, length);
    }
    if (usb && hardware)
    {
        supported = size == 1280 ? 131 : 1;
    }
    /* The first seconds can include a USB stall or a clock correction.
       Check elapsed wall time across complete hardware frames, then retry
       a rejected window without requiring another restart. */
    if (extra && !verified)
    {
        unsigned ms = local_ms();
        if (!frames)
        {
            since = ms;
        }
#ifndef CNM_CLIP
        if (!usb)
        {
            check_clock(ms);
        }
        else
#endif
        if (frames == 100)
        {
            unsigned elapsed = ms - since;
            measured = elapsed ? sample_hz[hardware] * 4000 / elapsed : 0;
            verified = elapsed >= 3900 && elapsed <= 4100;
            rejected = !verified;
        }
        if (++frames == 101)
        {
            frames = 0;
        }
    }
    unsigned id = hardware;
    if ((extra && !verified) || (usb && (size != 1280 ||
        (hardware == 1 && !boot_rate))))
    {
        id = 0;
    }
#ifndef CNM_CLIP
    if (extra && !usb && !verified)
    {
        /* The vendor listener still needs a 640-byte period. Withhold
           audio of unknown cadence instead of playing it at the wrong pitch. */
        memset(data, 0, size);
    }
#endif
    wide_input = id;
    /* Freeze format until the device reopens. A settings save cannot
       switch an existing MKV or a 16 kHz listener to another rate. */
    const uint8_t *source = id ? pcm : data;
    static uint8_t narrow[640];
    if (!id && size == 1280 && (capture_enabled || listening))
    {
        reduce(narrow, 640, data, size);
        source = narrow;
    }
    monitor_input(sample_hz[hardware], !!(listening || capture_enabled));
    if (listening)
    {
        clip_enqueue(source, id, stream_mode);
    }
    if (capture_enabled && job.rate == id && (!extra || verified))
    {
        uint8_t *slot = mic_data[mic_total % MIC_SLOTS];
        clip_copy(slot, source, id ? length : 640);
        barrier();
        ++mic_total;
    }
#ifdef CNM_CLIP
    if (listening || capture_enabled)
    {
        clip_usb_notify();
    }
#endif
    return size;
}

void *clip_frame(void *dst, const void *src, unsigned size)
{
    void *out = clip_copy(dst, src, size);
    if (!capture_enabled)
    {
        return out;
    }
    ++incoming;
    if (!frame_ready && frame_data && size >= 12 && size <= FRAME_LIMIT)
    {
        unsigned stamp = local_ms();
        unsigned target = clip_record_rate();
        if (target)
        {
            /* One frame costs 1000 units. Start one tick early and keep
               fractional credit when the sensor rounds a request up.
               Discard any backlog after a stall, never repeat a JPEG. */
            unsigned elapsed = stamp - last_stamp;
            last_stamp = stamp;
            if (target != last_target || elapsed >= 1000)
            {
                credit = 1000 + 10 * target;
            }
            else
            {
                credit += elapsed * target;
                if (credit >= 2000)
                {
                    credit = 1000 + 10 * target;
                }
            }
            last_target = target;
            if (credit < 1000)
            {
                return out;
            }
            credit -= 1000;
        }
        else
        {
            last_target = 0;
            if ((int32_t)(stamp - next_frame) < 0)
            {
                return out;
            }
        }
        clip_copy(frame_data, src, size);
        frame_time = stamp;
        barrier();
        frame_ready = size;
    }
    return out;
}

/* Only the stock alarm thread uses detector scratch space. Keep the stock
   decision and alarm timer intact. Record further positive comparisons
   separately while the stock alarm skips its normal comparison branch. */
static void positive(void)
{
    static unsigned previous, seen;
    unsigned stamp = local_ms();
    int fresh = !seen || stamp - previous >= 1800;
    previous = stamp;
    seen = 1;
    if (fresh)
    {
        ++events;
    }
    if (capture_enabled == 3 || (capture_enabled == 1 && fresh))
    {
        ++alarm_latched;
    }
}

/* Both alarm decoders build the same 8-bit JPEG prefix one bit at
   a time. Use their original codebooks and bit state. Keep the native
   decoder for longer symbols, without committing speculative reads. */
extern unsigned *const clip_bits;
extern const uint16_t clip_prefix[4][256];
extern unsigned stock_symbol(unsigned, unsigned, const uint8_t **);

unsigned clip_symbol(unsigned chroma, unsigned ac, const uint8_t **cursor)
{
    unsigned left = clip_bits[0], word = clip_bits[1];
    const uint16_t *table = clip_prefix[chroma * 2 + ac];
    /* A stock symbol or magnitude read leaves 0..7 buffered bits.
       Never fetch a byte if the current code already fits. Padding on
       the right with zeros is safe only after checking the code length. */
    if (left > 7)
    {
        return stock_symbol(chroma, ac, cursor);
    }
    unsigned code = table[(word << (8 - left)) & 255];
    unsigned length = code >> 8;
    if (length && length <= left)
    {
        clip_bits[0] = left - length;
        return code & 255;
    }
    const uint8_t *p = *cursor;
    unsigned next = *p;
    word = (word << 8) | next;
    code = table[(word >> left) & 255];
    length = code >> 8;
    if (!length)
    {
        return stock_symbol(chroma, ac, cursor);
    }
    *cursor = p + 1 + (next == 255);
    clip_bits[1] = word;
    clip_bits[0] = left + 8 - length;
    return code & 255;
}

int clip_detect(unsigned sensitivity)
{
    int hit = stock_compare(sensitivity);
    if (hit)
    {
#ifdef CNM_CLIP
        /* CNM checks suppression after the comparison. Return the original
           result even if the stock thread is going to suppress this hit. */
        unsigned ticks = stock_ticks();
        if (clip_gates[1] || (int32_t)(ticks - clip_gates[2]) <= 200 ||
            (int32_t)(ticks - clip_gates[0]) <= 1500 || (int32_t)(ticks - clip_gates[3]) <= 200)
        {
            return hit;
        }
#endif
        positive();
    }
    return hit;
}

int clip_observe(int source, struct alarm_picture *picture, unsigned held, unsigned scheduled)
{
    static unsigned borrowed;
    int ok = stock_snapshot(source, picture);
    if (!held || !scheduled || !(capture_enabled & 1) || !config_ref[MOTION])
    {
        if (borrowed)
        {
            /* Stock clears its comparison history on entry to the hold. */
            stock_reset_detector();
            borrowed = 0;
        }
        return ok;
    }
    if (!ok || !picture->jpeg || picture->size < 12 || picture->size > FRAME_LIMIT)
    {
        return ok;
    }
    stock_analyse(picture->jpeg, picture->size);
    borrowed = 1;
    unsigned ticks = stock_ticks();
    if (!clip_gates[1] && (int32_t)(ticks - clip_gates[2]) > 200 &&
        (int32_t)(ticks - clip_gates[0]) > 1500 && (int32_t)(ticks - clip_gates[3]) > 200)
    {
        unsigned sensitivity = config_ref[MOTION + 1];
        if (sensitivity <= 9)
        {
            clip_detect(sensitivity);
        }
    }
    return ok;
}

static unsigned handled;

static void stop(void)
{
    capture_enabled = 0;
    ftp_abort();
    running = 0;
    capture_reset();
}

static void start(void)
{
    capture_reset();
    handled = alarm_latched;
    frame_ready = 0;
    mic_read = mic_total;
    measured_at = now;
    baseline = incoming;
    source_rate = accepted_rate = signal = accepted = audible = 0;
    last_target = 0;
    next_frame = now;
    running = 1;
    report(WARMING);
    barrier();
    capture_enabled = job.mode;
    /* Wake the dormant video queue. The stock switch ignores code zero.
       Both motion and live-view request flags remain owned by stock code. */
    unsigned message[4] = {0};
    stock_video_message(message);
}

static int step(void)
{
    /* The 4 s recorder timeout can precede the 101st input period.
       Keep capture awake until configure() sees the verified rate.
       Native USB 16 kHz also supplies the 8 kHz compatibility mode. */
    if (hardware && !job.rate && (!usb || hardware != 1))
    {
        report(CHECKING);
        return 0;
    }
    unsigned n = mic_total;
    if (n - mic_read >= MIC_SLOTS)
    {
        return OVERFLOW;
    }
    while (mic_read != n)
    {
        const uint8_t *pcm = mic_data[mic_read++ % MIC_SLOTS];
        feed_pcm(pcm);
        if (!audible)
        {
            for (unsigned i = 0; i < (sample_hz[job.rate] * 2 / 25); ++i)
            {
                if (pcm[i])
                {
                    audible = 1;
                    break;
                }
            }
        }
    }
    unsigned bytes = frame_ready;
    if (bytes)
    {
        barrier();
        now = local_ms();
        feed_jpeg(bytes, frame_time);
        /* Motion reserves space for the pre-roll and FTP handshake. */
        unsigned delay = (job.mode & 1) && status_code != SENDING ? (bytes + 164) / 165 : 0;
        next_frame = frame_time + delay;
        barrier();
        frame_ready = 0;
    }
    unsigned hits = alarm_latched;
    if ((job.mode & 1) && hits != handled)
    {
        handled = hits;
        alarm_event();
    }
    unsigned elapsed = now - measured_at;
    if (elapsed >= 4000)
    {
        unsigned received = incoming;
        source_rate = (received - baseline) * 10000u / elapsed;
        accepted_rate = accepted * 10000u / elapsed;
        signal = audible ? 1 : 2;
        baseline = received;
        measured_at = now;
        accepted = audible = 0;
    }
    return record_step();
}

static void configure(void)
{
    struct clip_job candidate = {0};
    unsigned value = setting();
    int reason = OFF;
    if (value != 65535 && value >= 1024)
    {
        if ((value & 1024) && !config_ref[MOTION])
        {
            reason = ALARM_ERROR;
        }
        else if (settings(&candidate.dest))
        {
            reason = FTP_CONFIG;
        }
        else
        {
            candidate.mode = value >> 10;
            candidate.rate = wide_input;
            candidate.byte_pcm = stream_mode == 1;
            candidate.duration = (value & 1023) * 1000;
        }
    }
    if (writing)
    {
        return;
    }
    /* Require two matching reads before starting an upload after a change. */
    static struct clip_job previous;
    if (memcmp(&candidate, &previous, sizeof(candidate)))
    {
        previous = candidate;
        stop();
        memset(&job, 0, sizeof(job));
        report(WAIT_SETTINGS);
        return;
    }
    if (!candidate.mode)
    {
        if (job.mode)
        {
            stop();
            memset(&job, 0, sizeof(job));
        }
        report(reason);
        return;
    }
    if (!job.mode)
    {
        job = candidate;
        retry_at = now;
    }
}

int ram_test(void)
{
#ifdef CNM_CLIP
    clip_usb_start();
#endif
    unsigned last_check = local_ms() - 250;
    for (;;)
    {
#ifdef CNM_CLIP
        clip_usb_tick();
#endif
        now = local_ms();
        clip_pump(now);
        if (now - last_check >= 250)
        {
            last_check = now;
            configure();
        }
        if (job.mode && !running && (int32_t)(now - retry_at) >= 0)
        {
            start();
        }
        if (running)
        {
            int error = step();
            if (error)
            {
                stop();
                report(error == FTP_ERROR ? ftp_problem() : error);
                retry_at = now + 5000;
            }
        }
        /* Give a busy live encoder a smaller boost than microphone
           capture. Keep the recorder and idle worker at normal priority. */
        static unsigned boosted;
        unsigned boost = !running && clip_listening() && clip_depth >= 4;
        if (boost != boosted)
        {
            clip_priority(boost ? -4 : 0);
            boosted = boost;
        }
#ifdef CNM_CLIP
        clip_usb_wait(running ? 5 : clip_listening() ? 10 : 150);
#else
        cs_poll(0, 0, running ? 5 : clip_listening() ? 10 : 150);
#endif
    }
}

static void *worker(void *unused)
{
    (void)unused;
    ram_test();
    return NULL;
}

int clip_launch(void *handle, void *attr, void *(*video)(void *), void *arg)
{
    int result = stock_start_thread(handle, attr, video, arg);
    if (!result && stock_start_thread(&worker_handle, NULL, worker, NULL))
    {
        report(UNAVAILABLE);
    }
    return result;
}
