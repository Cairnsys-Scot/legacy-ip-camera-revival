#ifndef CAIRNSYS_LOCAL_IO_H
#define CAIRNSYS_LOCAL_IO_H

#include "speaker.h"

struct local_io
{
    struct camera_io api;
    int fd[2];
    int use_eth0;
    unsigned port;
};

/* Device configuration only. No host or URL input from a request. */
void local_init(struct local_io *, unsigned port, int use_eth0);
int cs_write(int, const void *, unsigned);
int cs_gettimeofday(uint32_t tv[2], void *);
uint32_t local_ms(void);

#endif
