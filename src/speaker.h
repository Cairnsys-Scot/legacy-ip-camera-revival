#ifndef CAIRNSYS_SPEAKER_H
#define CAIRNSYS_SPEAKER_H

#include <stdint.h>

enum channel
{
    CONTROL,
    MEDIA
};

/* All I/O is restricted to the device's own camera service. Callbacks must
   complete exactly the requested length or return a nonzero error by deadline.
   close_all must be idempotent, including when only CONTROL has opened. */
struct camera_io
{
    void *context;
    int (*open_local)(void *, enum channel);
    int (*send_exact)(void *, enum channel, const uint8_t *, unsigned);
    int (*read_exact)(void *, enum channel, uint8_t *, unsigned);
    int (*poll_control)(void *);
    void (*close_all)(void *);
};

struct speaker
{
    const struct camera_io *io;
    uint32_t last_ms;
    uint32_t ping_ms;
    uint32_t count;
    int active;
};

/* A single, zero-initialised instance. Serialize all calls in the server.
   The HTTPS layer owns access checks and the random per-session token. */
int speaker_start(struct speaker *, const struct camera_io *, const uint8_t *, unsigned,
                  const uint8_t *, unsigned, uint32_t);
int speaker_frame(struct speaker *, const uint8_t *, unsigned, uint32_t, uint32_t);
void speaker_tick(struct speaker *, uint32_t);
void speaker_stop(struct speaker *);

/* Call after verifying HTTPS, method, headers, origin, identity and permissions.
   Handles are private server references to validated sessions. Never pass
   browser-provided integers as handles. */
enum operation
{
    TALK_START,
    TALK_FRAME,
    TALK_STOP
};

struct talk_route
{
    struct speaker engine;
    uint32_t owner;
};

struct talk_request
{
    enum operation action;
    uint32_t handle;
    const uint8_t *body;
    unsigned length;
    const uint8_t *user;
    unsigned nuser;
    const uint8_t *password;
    unsigned npass;
};

int talk_post(struct talk_route *, const struct camera_io *, const struct talk_request *,
              uint32_t, uint32_t);
void talk_expire(struct talk_route *, uint32_t);

#endif
