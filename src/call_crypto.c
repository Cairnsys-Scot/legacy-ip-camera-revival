#include "call_crypto.h"
#include "local_io.h"
#include <mbedtls/memory_buffer_alloc.h>
#include <mbedtls/platform_util.h>
#include <string.h>

extern void _exit(int) __attribute__((noreturn));
void abort(void)
{
    _exit(1);
}

void exit(int status)
{
    _exit(status);
}

static uint64_t arena[24576];
static mbedtls_pk_context key;
mbedtls_ssl_config server_config;
mbedtls_ctr_drbg_context rng;
mbedtls_x509_crt crt;
#ifdef CAMERA_SYSTEM
struct provision identity;
extern int system_certificate(mbedtls_pk_context *);
extern int cs_open(const char *, int, int);
extern int cs_close(int);
extern int cs_read(int, void *, unsigned);
#else
struct provision identity = {.seed = "CS-RAM-ONLY-PROVISION-V1"};
#endif

void report_code(const char *message, int code)
{
    char buf[14];
    unsigned i = sizeof(buf);
    buf[--i] = '\n';
    unsigned d = code < 0 ? -(unsigned)code : (unsigned)code;
    do
    {
        unsigned q = ((uint64_t)d * 0xcccccccdu) >> 35;
        buf[--i] = '0' + (d - 10*q);
        d = q;
    } while (d);
    if (code < 0)
    {
        buf[--i] = '-';
    }
    cs_write(1, message, strlen(message));
    cs_write(1, buf+i, sizeof(buf)-i);
}

#ifdef CAMERA_SYSTEM
/* The original service and the mic build's failure path wait for the
   kernel. An install secret alone is never used as the DRBG seed. */
static int kernel_entropy(void *unused, unsigned char *p, size_t n)
{
    (void)unused;
#ifdef MIC_VIEWER
    extern int mic_entropy(unsigned char *, size_t);
    if (!mic_entropy(p, n))
    {
        return 0;
    }
    cs_write(1, "CS MIC FALLBACK\n", 16);
#endif
    int fd = cs_open("/dev/random", 0, 0);
    if (fd < 0)
    {
        return -1;
    }
    size_t done = 0;
    while (done < n)
    {
        int got = cs_read(fd, p + done, n - done);
        if (got == -4)
        {
            continue;
        }
        if (got <= 0 || (size_t)got > n - done)
        {
            break;
        }
        done += got;
    }
    cs_close(fd);
    if (done != n)
    {
        mbedtls_platform_zeroize(p, n);
        return -1;
    }
    return 0;
}
#else
static int one_time_seed(void *unused, unsigned char *p, size_t n)
{
    (void)unused;
    static int consumed;
    if (consumed || n != sizeof(identity.seed))
    {
        return -1;
    }
    consumed = 1;
    memcpy(p, identity.seed, n);
    mbedtls_platform_zeroize(identity.seed, sizeof(identity.seed));
    return 0;
}
#endif

int crypto_start(void)
{
#ifndef CAMERA_SYSTEM
    if (!identity.cert_len || identity.cert_len > sizeof(identity.cert) ||
        !identity.key_len || identity.key_len > sizeof(identity.key) ||
        !memcmp(identity.seed, "CS-RAM-ONLY-PROVISION-V1", 24))
    {
        return -1;
    }
#endif
    mbedtls_memory_buffer_alloc_init((unsigned char *)arena, sizeof(arena));
    mbedtls_ctr_drbg_init(&rng);
    mbedtls_ctr_drbg_set_entropy_len(&rng, sizeof(identity.seed));
    mbedtls_pk_init(&key);
    mbedtls_x509_crt_init(&crt);
    mbedtls_ssl_config_init(&server_config);
#ifdef CAMERA_SYSTEM
    int rc = mbedtls_ctr_drbg_seed(&rng, kernel_entropy, NULL, identity.address, 4);
    if (!rc)
    {
        rc = system_certificate(&key);
    }
#else
    int rc = mbedtls_ctr_drbg_seed(&rng, one_time_seed, NULL, NULL, 0);
#endif
    if (!rc)
    {
        rc = mbedtls_x509_crt_parse_der(&crt, identity.cert, identity.cert_len);
    }
#ifndef CAMERA_SYSTEM
    if (!rc)
    {
        rc = mbedtls_pk_parse_key(&key, identity.key, identity.key_len, NULL, 0,
                                  mbedtls_ctr_drbg_random, &rng);
    }
    mbedtls_platform_zeroize(identity.key, sizeof(identity.key));
#endif
    if (!rc)
    {
        rc = mbedtls_pk_check_pair(&crt.pk, &key, mbedtls_ctr_drbg_random, &rng);
    }
    if (!rc)
    {
        rc = mbedtls_ssl_config_defaults(&server_config, MBEDTLS_SSL_IS_SERVER,
                                         MBEDTLS_SSL_TRANSPORT_STREAM, MBEDTLS_SSL_PRESET_DEFAULT);
    }
    if (!rc)
    {
        mbedtls_ssl_conf_rng(&server_config, mbedtls_ctr_drbg_random, &rng);
        rc = mbedtls_ssl_conf_own_cert(&server_config, &crt, &key);
    }
    return rc;
}

void crypto_stop(void)
{
    mbedtls_ssl_config_free(&server_config);
    mbedtls_x509_crt_free(&crt);
    mbedtls_pk_free(&key);
    mbedtls_ctr_drbg_free(&rng);
    mbedtls_memory_buffer_alloc_free();
    mbedtls_platform_zeroize(arena, sizeof(arena));
    mbedtls_platform_zeroize(&identity, sizeof(identity));
}
