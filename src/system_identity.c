/* Temporary address-specific TLS identity for the booted camera only.
   No PC key, certificate authority or persisted random state. */
#include "call_crypto.h"
#include "local_io.h"
#include <mbedtls/oid.h>
#include <mbedtls/sha256.h>
#include <string.h>

static void public_fingerprint(const unsigned char sum[32])
{
    static const char hex[] = "0123456789ABCDEF";
    char line[112] = "CS CERT SHA256 ";
    unsigned offset = strlen(line);
    for (unsigned i = 0; i < 32; ++i)
    {
        line[offset++] = hex[sum[i] >> 4];
        line[offset++] = hex[sum[i] & 15];
        line[offset++] = i == 31 ? '\n' : ':';
    }
    cs_write(1, line, offset);
}

int system_certificate(mbedtls_pk_context *key)
{
    int rc;
    unsigned char serial[16], digest[32];
    /* One GeneralNames SEQUENCE containing iPAddress [7], four network bytes. */
    unsigned char san[8] = {0x30, 6, 0x87, 4};
    memcpy(san + 4, identity.address, 4);
    mbedtls_x509write_cert cert;
    mbedtls_x509write_crt_init(&cert);
    const char *name = "CN=Cairnsys Camera";
    rc = mbedtls_pk_setup(key, mbedtls_pk_info_from_type(MBEDTLS_PK_ECKEY));
    if (!rc)
    {
        rc = mbedtls_ecp_gen_key(MBEDTLS_ECP_DP_SECP256R1, mbedtls_pk_ec(*key),
                                  mbedtls_ctr_drbg_random, &rng);
    }
    if (!rc)
    {
        rc = mbedtls_ctr_drbg_random(&rng, serial, sizeof(serial));
    }
    if (!rc)
    {
        serial[0] = (serial[0] & 0x7f) | 1;
        mbedtls_x509write_crt_set_version(&cert, MBEDTLS_X509_CRT_VERSION_3);
        mbedtls_x509write_crt_set_md_alg(&cert, MBEDTLS_MD_SHA256);
        mbedtls_x509write_crt_set_subject_key(&cert, key);
        mbedtls_x509write_crt_set_issuer_key(&cert, key);
        rc = mbedtls_x509write_crt_set_serial_raw(&cert, serial, sizeof(serial));
    }
    if (!rc)
    {
        rc = mbedtls_x509write_crt_set_subject_name(&cert, name);
    }
    if (!rc)
    {
        rc = mbedtls_x509write_crt_set_issuer_name(&cert, name);
    }
    if (!rc)
    {
        /* Cold boot may precede clock sync. The key lifetime is the active
           binding, even though the browser needs a fixed calendar window. */
        rc = mbedtls_x509write_crt_set_validity(&cert, "20260101000000", "20351231235959");
    }
    if (!rc)
    {
        rc = mbedtls_x509write_crt_set_basic_constraints(&cert, 0, -1);
    }
    if (!rc)
    {
        rc = mbedtls_x509write_crt_set_key_usage(&cert, MBEDTLS_X509_KU_DIGITAL_SIGNATURE);
    }
    if (!rc)
    {
        rc = mbedtls_x509write_crt_set_extension(&cert, MBEDTLS_OID_SUBJECT_ALT_NAME,
                MBEDTLS_OID_SIZE(MBEDTLS_OID_SUBJECT_ALT_NAME), 0, san, sizeof(san));
    }
    if (!rc)
    {
        rc = mbedtls_x509write_crt_der(&cert, identity.cert, sizeof(identity.cert),
                                        mbedtls_ctr_drbg_random, &rng);
        if (rc > 0 && (unsigned)rc <= sizeof(identity.cert))
        {
            identity.cert_len = rc;
            memmove(identity.cert, identity.cert + sizeof(identity.cert) - rc, rc);
            rc = mbedtls_sha256(identity.cert, identity.cert_len, digest, 0);
            if (!rc)
            {
                public_fingerprint(digest);
            }
        }
        else if (!rc)
        {
            rc = -1;
        }
    }
    mbedtls_x509write_crt_free(&cert);
    return rc;
}
