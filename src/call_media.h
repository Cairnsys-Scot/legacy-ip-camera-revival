#ifndef CALL_MEDIA_H
#define CALL_MEDIA_H
#include <stdint.h>

enum
{
    VIDEO = 1,
    LISTEN = 2,
    TALK = 4,
    JPEG_LIMIT = 98304,
    AUDIO_SIZE = 656,
    SLICE = 1024
};

struct call_media
{
    uint8_t tail[687], audio[32][AUDIO_SIZE], jpeg[JPEG_LIMIT];
    unsigned head, used, pending, size, sent, complete, last, flags;
    uint32_t next, since;
    unsigned slice_ms;
#ifdef CAMERA_VIEWER
    unsigned good, pressure;
#endif
};

/* Feed authenticated, local response bodies. Only one JPEG and up to 32 audio
   packets are retained. A slow browser cannot grow the queue. */
void media_set(struct call_media *, unsigned, uint32_t);
void media_asf(struct call_media *, const uint8_t *, unsigned);
int media_jpeg(struct call_media *, const uint8_t *, unsigned);
unsigned media_next(struct call_media *, uint32_t, uint8_t out[SLICE + 1]);
#ifdef CAMERA_VIEWER
void media_feedback(struct call_media *, uint32_t);
#endif

#endif
