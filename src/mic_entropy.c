/* Experimental, per-installation input to Mbed TLS. Speech, ambient noise,
   a timer or this old kernel's urandom alone never authorize startup. */
#include "call_crypto.h"
#include <mbedtls/hkdf.h>
#include <mbedtls/platform_util.h>

extern int cs_open(const char *, int, int);
extern int cs_read(int, void *, unsigned);
extern int cs_close(int);
extern int cs_unlink(const char *);

static volatile unsigned char provision[49] = "\0CS-MIC-PER-DEVICE-SECRET-V1";
static unsigned char salt[32];
static uint32_t sequence;

static int read_full(const char *name, unsigned char *out, unsigned n)
{
    int fd = cs_open(name, 0, 0);
    if (fd < 0)
    {
        return -1;
    }
    while (n)
    {
        int got = cs_read(fd, out, n);
        if (got == -4)
        {
            continue;
        }
        if (got <= 0 || (unsigned)got > n)
        {
            break;
        }
        out += got;
        n -= got;
    }
    cs_close(fd);
    return n ? -1 : 0;
}

int mic_entropy(unsigned char *out, size_t n)
{
    if (provision[0] != 1 || sequence == UINT32_MAX || n != 48)
    {
        return -1;
    }
    if (!sequence)
    {
        if (read_full("/tmp/cs-mic", salt, sizeof(salt)))
        {
            return -1;
        }
        cs_unlink("/tmp/cs-mic");
    }
    struct
    {
        unsigned char context[12];
        uint32_t number;
        unsigned char os[48];
    } info = {"ctls-boot-v1", ++sequence, {0}};
    int rc = read_full("/dev/urandom", info.os, sizeof(info.os));
    if (!rc)
    {
        rc = mbedtls_hkdf(mbedtls_md_info_from_type(MBEDTLS_MD_SHA256),
                          salt, sizeof(salt), (const unsigned char *)provision + 1, 48,
                          (const unsigned char *)&info, sizeof(info), out, n);
    }
    mbedtls_platform_zeroize(&info, sizeof(info));
    return rc;
}
