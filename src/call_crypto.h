#ifndef CALL_CRYPTO_H
#define CALL_CRYPTO_H
#include <mbedtls/ssl.h>
#include <mbedtls/ctr_drbg.h>

/* RAM trials use a one-shot seed. A system build never stores a random seed. */
struct provision
{
    unsigned char seed[48];
    unsigned char peer[4];
    unsigned short cert_len, key_len;
    unsigned char cert[1024], key[256];
#ifdef CAMERA_SYSTEM
    unsigned char address[4];
#elif defined(CAMERA_VIEWER)
    uint32_t minutes;
#endif
};

extern struct provision identity;
extern mbedtls_ssl_config server_config;
extern mbedtls_ctr_drbg_context rng;
extern mbedtls_x509_crt crt;
int crypto_start(void);
void crypto_stop(void);
void report_code(const char *, int);
#endif
