/* VGA request, limited to the two reviewed no-MMU layouts. Only the
   camera reader runs the transaction, already under the stock mode mutex.
   A new boot starts at stock timing. No rate is written to settings. */
#include "clip.h"

extern int stock_camera_read(int, void *, unsigned);
extern int stock_mixer(int, unsigned, unsigned *);
extern const volatile uint8_t *const clip_resolution;
extern int stock_format(char *, const char *, ...);

#ifdef CNM_CLIP
enum { MODE = 0xf1e00, HEAD = 0x164530 };
#else
enum { MODE = 0x11b9a4, HEAD = 0x19fb14 };
#endif

enum { NORMAL, WAITING, APPLIED, AUDIO_LIMIT, UNSUPPORTED, REJECTED };
static volatile unsigned active_rate = 15;
static volatile unsigned request, state;

static unsigned read_word(unsigned address)
{
    return *(const volatile unsigned *)address;
}

static int ram(unsigned address)
{
    unsigned physical = address & 0x7fffffffu;
    return !(address & 3) && physical >= 0x180000 && physical <= 0x1000000 - 512;
}

static int compatible(void)
{
    static const unsigned code[] =
    {
        0xe3510005, 0x03a03aa2, 0x13a03a51, 0x02833ec2,
        0x12833e61, 0x0283300a, 0x12833005,
#ifdef CNM_CLIP
        0xe2850004,
#else
        0xe2840004,
#endif
        0xe24b1018, 0xe3a02004, 0x050b3018, 0x150b3018
    };
    for (unsigned i = 0; i < sizeof(code) / sizeof(*code); ++i)
    {
        if (read_word(MODE + i * 4) != code[i])
        {
            return 0;
        }
    }
#ifdef CNM_CLIP
    if (read_word(0xf3c84) != HEAD || read_word(0xf2e80) != 0xebfffbc0)
#else
    if (read_word(0x11dc68) != HEAD || read_word(0x11ca34) != 0xebfffbb7)
#endif
    {
        return 0;
    }
    unsigned cam = read_word(HEAD) - 4;
    if (!ram(cam) || read_word(HEAD+4) != cam+4 || read_word(cam+4) != HEAD ||
        read_word(cam+8) != HEAD || read_word(cam+244) != 5)
    {
        return 0;
    }
    unsigned frame = read_word(cam+96) >> 24;
#ifdef CNM_CLIP
    /* Unlike Storage Options, CNM looks up the VGA frame index. */
    return read_word(cam+328) == 3 && frame && frame == (read_word(cam+344) & 255);
#else
    unsigned dev = read_word(cam+12);
    return read_word(0x19fb38) == 3 && frame == 1 && ram(dev) &&
           read_word(dev+212) == 0x18011d0f;
#endif
}

void clip_set_rate(unsigned rate)
{
    if (rate && rate <= 30 && *clip_resolution == 32)
    {
        state = WAITING;
        request = rate;
    }
}

void clip_audio_limit(void)
{
    if (active_rate > 15 && !request)
    {
        state = AUDIO_LIMIT;
        request = 15;
    }
}

unsigned clip_record_rate(void)
{
    return state == APPLIED || state == AUDIO_LIMIT ? active_rate : 0;
}

int clip_rate_status(char *out)
{
    return stock_format(out, "var cs_vga=%u,cs_vstate=%u,cs_vmode=%u;\n",
                        active_rate, state, *clip_resolution);
}

static void change_rate(int fd, unsigned rate)
{
    if (!compatible())
    {
        state = UNSUPPORTED;
        return;
    }
    unsigned mode = 5;
    volatile uint32_t *const eq = (volatile uint32_t *)(MODE + 4);
    if (rate != 15)
    {
        unsigned interval = rate == 1 ? 9999990u : 10000000u / rate;
        eq[4] = 0x02833000 | (interval & 255);
        eq[2] = 0x02833c00 | ((interval >> 8) & 255);
        eq[0] = 0x03a03800 | (interval >> 16);
    }
    int result = stock_mixer(fd, 0, &mode);
    if (rate != 15)
    {
        eq[0] = 0x03a03aa2;
        eq[2] = 0x02833ec2;
        eq[4] = 0x0283300a;
    }
    if (result)
    {
        /* Re-issue the unmodified mode after an unsuccessful commit. */
        if (!stock_mixer(fd, 0, &mode))
        {
            active_rate = 15;
        }
        state = REJECTED;
        return;
    }
    active_rate = rate;
    if (state != AUDIO_LIMIT)
    {
        state = APPLIED;
    }
}

int clip_video_read(int fd, void *dst, unsigned bytes)
{
    unsigned rate = request;
    if (*clip_resolution != 32)
    {
        active_rate = 15;
        request = 0;
        state = NORMAL;
    }
    else if (rate)
    {
        request = 0;
        change_rate(fd, rate);
    }
    return stock_camera_read(fd, dst, bytes);
}
