/* CNM 21.37.2.47 only. The W90N745 has no MMU. Use the running host's
   read-only OHCI frame number as the media clock. Leave Linux time alone. */
#include "clip.h"

extern int cs_pipe(int *);
extern int cs_fcntl(int, int, int);
extern int cs_read(int, void *, unsigned);
extern int cs_close(int);
extern int cs_poll(void *, unsigned, int);

static volatile unsigned sequence, base, frame, wall, available;
volatile unsigned clip_usb_clock, clip_usb_wakes;
static int reader = -1;
static volatile int writer = -1;

static unsigned read_word(unsigned address)
{
    return *(const volatile uint32_t *)address;
}

static int controller(void)
{
    /* The packager pins the kernel including OHCI initialisation.
       Test resident code here because boot sections may be reclaimed.
       Addresses are file offsets plus the 0x8000 Linux load address. */
    return read_word(0x82df8) == 0xe1d108b0 && read_word(0x852cc) == 0xe595201c &&
           read_word(0x852e0) == 0xe5812034 && read_word(0x853f4) == 0x27782edf;
}

static int running(void)
{
    return (read_word(0xfff05004) & 0xc0) == 0x80 &&
           (read_word(0xfff05034) & 0x3fff) == 11999;
}

static unsigned frame_number(void)
{
    return read_word(0xfff0503c) & 65535;
}

void clip_usb_start(void)
{
    if (!controller())
    {
        return;
    }
    base = wall = clip_wall_ms();
    frame = frame_number();
    available = 1;

    /* OABI sys_pipe. The descriptor pair is private to the worker and
       microphone threads. Either end must be safe to use without blocking. */
    int fds[2];
    if (!cs_pipe(fds))
    {
        if (!cs_fcntl(fds[0], 4, 04000) && !cs_fcntl(fds[1], 4, 04000))
        {
            reader = fds[0];
            writer = fds[1];
        }
        else
        {
            cs_close(fds[0]);
            cs_close(fds[1]);
        }
    }
}

/* Only the worker extends the 16-bit clock. It wakes at least every
   150 nominal ms. Keep an epoch across wrap, host reset or suspend.
   A stalled controller falls back to elapsed Linux time. */
void clip_usb_tick(void)
{
    if (!available)
    {
        return;
    }
    unsigned w = clip_wall_ms(), f = frame_number();
    unsigned dw = w - wall, df = (f - frame) & 65535;
    int use = running() && df <= 15000 && (df || (clip_usb_clock && dw < 10));
    unsigned step = use ? df : dw < 15000 ? dw : 0;
    ++sequence;
    base += step;
    frame = f;
    wall = w;
    clip_usb_clock = use;
    ++sequence;
}

/* No locks or retry loops in the capture threads. If a reader was
   preempted by an update it can use the worker's newly sampled time. */
uint32_t local_ms(void)
{
    if (!available)
    {
        return clip_wall_ms();
    }
    unsigned s = sequence;
    unsigned t = base;
    if (s & 1)
    {
        return t;
    }
    unsigned dt = clip_usb_clock ? (frame_number() - frame) & 65535 : clip_wall_ms() - wall;
    return sequence != s || dt > 15000 ? base : t + dt;
}

void clip_usb_notify(void)
{
    int fd = writer;
    if (fd >= 0)
    {
        cs_write(fd, "A", 1);
    }
}

void clip_usb_wait(int ms)
{
    if (reader < 0)
    {
        cs_poll(0, 0, ms);
        return;
    }
    struct
    {
        int fd;
        short events, ready;
    } p = {reader, 1, 0};
    if (cs_poll(&p, 1, ms) > 0 && (p.ready & 1))
    {
        uint8_t events[32];
        if (cs_read(reader, events, sizeof(events)) > 0)
        {
            ++clip_usb_wakes;
        }
    }
}
