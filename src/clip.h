/* Native Storage Options recorder. Data belongs to the running camera. */
#ifndef CLIP_H
#define CLIP_H
#include <stdint.h>
#include <string.h>
#include "local_io.h"

#ifdef CNM_CLIP
uint32_t clip_wall_ms(void);
extern volatile unsigned clip_usb_clock, clip_usb_wakes;
void clip_usb_start(void);
void clip_usb_tick(void);
void clip_usb_notify(void);
void clip_usb_wait(int);
#endif

enum clip_state
{
    OFF, CHECKING, WARMING, ARMED, SENDING, STARTING, FTP_CONFIG,
    STREAM_ERROR, ALARM_ERROR, FTP_ERROR, OVERFLOW, UNAVAILABLE, NO_AUDIO,
    FTP_CONNECT, FTP_AUTH, FTP_FOLDER, FTP_DATA, FTP_STORE, FTP_RENAME, WAIT_SETTINGS
};

enum
{
    PRE = 4000, FRAME_LIMIT = 98304
};

struct destination
{
    uint8_t ip[4];
    unsigned port, passive;
    char user[65], pass[65], dir[65];
};

struct clip_job
{
    unsigned mode, duration, rate, byte_pcm;
    struct destination dest;
};
enum { PCM_MAX = 3840 };
extern const unsigned sample_hz[8];
extern volatile unsigned clip_sent, clip_skipped, clip_stalls;
unsigned clip_listening(void);
unsigned clip_pending(void);
void clip_set_rate(unsigned);
void clip_audio_limit(void);
unsigned clip_record_rate(void);
int clip_rate_status(char *);
void clip_pump(unsigned ms);
extern void *clip_copy(void *, const void *, unsigned);
extern volatile unsigned clip_overrun, clip_depth;
void clip_enqueue(const uint8_t *, unsigned, unsigned);
extern struct clip_job job;
extern uint32_t now;
extern volatile unsigned clips_saved, last_rate, status_code;
extern void *stock_camera_copy(void *, const void *, unsigned);
void report(unsigned state);
void capture_reset(void);
void feed_pcm(const uint8_t *p);
extern uint8_t *volatile frame_data;
void feed_jpeg(unsigned n, unsigned stamp);
void alarm_event(void);
int record_step(void);
void ftp_abort(void);
int ftp_start(void);
int ftp_step(void);
int ftp_write(const uint8_t *p, unsigned len);
void ftp_finish(void);
int ftp_problem(void);
#endif
