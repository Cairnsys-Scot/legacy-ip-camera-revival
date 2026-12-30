#ifndef CALL_LOCAL_H
#define CALL_LOCAL_H
#include "call_media.h"
#include "local_io.h"

struct http_feed
{
    struct local_io io;
    char header[1536];
    unsigned used, ready;
    uint32_t since;
};

struct call
{
    struct call_media media;
    struct http_feed picture, listen;
    struct local_io output;
    struct speaker speaker;
    uint8_t login[25];
    unsigned user, pass, logged, controls;
    uint32_t last_audio, last_picture;
#ifdef CAMERA_VIEWER
    struct http_feed setting, command;
    unsigned operation, value, moving, releasing, retries;
    uint32_t moved, renewed;
    unsigned requested;
    uint32_t changed;
#endif
};

void call_init(struct call *);
int call_input(struct call *, uint8_t *, unsigned);
int call_step(struct call *, uint32_t, uint8_t *);
void call_close(struct call *);
#endif
