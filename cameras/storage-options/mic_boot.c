/* One foreground pass before camera&. Only a SHA-256 digest is passed to
   ctls through an exclusive, owner-only RAM file. No kernel entropy credit. */
#include <stdint.h>
#include <mbedtls/sha256.h>
#include <mbedtls/platform_util.h>

extern int cs_open(const char *, int, int);
extern int cs_close(int);
extern int cs_ioctl(int, unsigned, void *);
extern int cs_poll(void *, unsigned, int);
extern int cs_read(int, void *, unsigned);
extern int cs_write(int, const void *, unsigned);
extern int cs_setitimer(int, void *, void *);

struct pollfd
{
    int fd;
    short events;
    short returned;
};

#define NOTE(s) cs_write(1, s "\n", sizeof(s))
#define FRAMES 48
#define WORDS 320
static uint16_t pcm[WORDS], prior[WORDS];

/* Stuck/muted/repeating input checks, not an entropy estimate. Each of four
   windows must show activity. Allow the codec to pad low bits with zero. */
static int collect(int fd, unsigned char digest[32])
{
    mbedtls_sha256_context hash;
    mbedtls_sha256_init(&hash);
    int rc = mbedtls_sha256_starts(&hash, 0);
    unsigned frame = 0, used = 0, changes = 0, repeated = 0;
    unsigned short last = 0, hist[256] = {0};
    unsigned peak = 0;
    struct pollfd wait = {fd, 1, 0};
    unsigned idle = 0;
    for (unsigned i = 0; !rc && frame < FRAMES + 4 && i < 220; i++)
    {
        if (++idle > 25)
        {
            break;
        }
        int rv = cs_poll(&wait, 1, 80);
        if (rv == 0 || rv == -4)
        {
            continue;
        }
        if (rv < 0 || !(wait.returned & 1))
        {
            break;
        }
        int n = cs_read(fd, (unsigned char *)pcm + used, sizeof(pcm) - used);
        if (n == -11 || n == -4)
        {
            continue;
        }
        if (n <= 0 || (unsigned)n > sizeof(pcm) - used)
        {
            break;
        }
        idle = 0;
        used += n;
        if (used != sizeof(pcm))
        {
            continue;
        }
        used = 0;
        if (++frame <= 4)
        {
            continue;
        }
        unsigned different = 0;
        for (unsigned j = 0; j < WORDS; j++)
        {
            unsigned short x = pcm[j];
            changes += x != last;
            different |= x ^ prior[j];
            last = prior[j] = x;
            unsigned hits = ++hist[(x ^ (x >> 8)) & 255];
            if (hits > peak)
            {
                peak = hits;
            }
        }
        repeated += !different;
        rc = mbedtls_sha256_update(&hash, (unsigned char *)pcm, sizeof(pcm));
        if ((frame - 4) % 12 == 0)
        {
            if (changes < 480 || peak > 2880 || repeated > 2)
            {
                rc = -1;
                break;
            }
            peak = changes = repeated = 0;
            mbedtls_platform_zeroize(hist, sizeof(hist));
        }
    }
    if (!rc && frame == FRAMES + 4)
    {
        rc = mbedtls_sha256_finish(&hash, digest);
    }
    else
    {
        rc = -1;
    }
    mbedtls_sha256_free(&hash);
    mbedtls_platform_zeroize(hist, sizeof(hist));
    mbedtls_platform_zeroize(pcm, sizeof(pcm));
    mbedtls_platform_zeroize(prior, sizeof(prior));
    return rc;
}

static int sample_once(unsigned char digest[32])
{
    int fd = cs_open("/dev/dsp0", 04002, 0);
    if (fd < 0)
    {
        NOTE("CS MIC OPEN");
        return -1;
    }
    int mixer = cs_open("/dev/mixer0", 2, 0);
    int rate = 8000, channels = 1, fmt = 16, level = 0x6464;
    /* The vendor requests all three settings without branching on the
       return values. Only sample activity matters for this capture. */
    if (cs_ioctl(fd, 0xc0045002u, &rate) || rate != 8000)
    {
        NOTE("CS MIC RATE");
    }
    if (cs_ioctl(fd, 0xc0045006u, &channels) || channels != 1)
    {
        NOTE("CS MIC CHANNELS");
    }
    if (cs_ioctl(fd, 0xc0045005u, &fmt) || fmt != 16)
    {
        NOTE("CS MIC FORMAT");
    }
    if (mixer >= 0)
    {
        cs_ioctl(mixer, 0xc0044d07u, &level);
    }
    cs_read(fd, pcm, 4);
    int rc = collect(fd, digest);
    if (mixer >= 0)
    {
        level = 0;
        cs_ioctl(mixer, 0xc0044d07u, &level);
        cs_close(mixer);
    }
    cs_close(fd);
    return rc;
}

int ram_test(void)
{
    /* ARM Linux ITIMER_REAL. Independent of the poll and short-read limits. */
    int timer[4] = {0, 0, 30, 0};
    if (cs_setitimer(0, timer, 0))
    {
        NOTE("CS MIC TIMER");
        return 0;
    }
    NOTE("CS MIC START");
    unsigned char digest[32];
    int rc = -1;
    for (unsigned attempt = 0; attempt < 12 && rc; ++attempt)
    {
        if (attempt)
        {
            cs_poll((void *)0, 0, 2000);
        }
        rc = sample_once(digest);
    }
    if (!rc)
    {
        int out = cs_open("/tmp/cs-mic", 0301, 0600);
        rc = -1;
        if (out >= 0)
        {
            rc = cs_write(out, digest, sizeof(digest)) == sizeof(digest) ? 0 : -1;
            cs_close(out);
        }
    }
    mbedtls_platform_zeroize(digest, sizeof(digest));
    if (rc)
    {
        NOTE("CS MIC UNAVAILABLE");
    }
    else
    {
        NOTE("CS MIC PASS");
    }
    return 0;
}
