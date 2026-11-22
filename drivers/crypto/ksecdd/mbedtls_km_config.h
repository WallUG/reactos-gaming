#ifndef KSECDD_MBEDTLS_KM_CONFIG_H
#define KSECDD_MBEDTLS_KM_CONFIG_H

#include <stddef.h>

void *KsecMbedCalloc(size_t Count, size_t Size);
void KsecMbedFree(void *Pointer);

#define MBEDTLS_NO_UDBL_DIVISION

#define MBEDTLS_PLATFORM_C
#define MBEDTLS_PLATFORM_NO_STD_FUNCTIONS
#define MBEDTLS_PLATFORM_MEMORY
#define MBEDTLS_PLATFORM_CALLOC_MACRO KsecMbedCalloc
#define MBEDTLS_PLATFORM_FREE_MACRO   KsecMbedFree
#define MBEDTLS_PLATFORM_SNPRINTF_MACRO _snprintf

#define MBEDTLS_AES_C
#define MBEDTLS_AES_ROM_TABLES
#define MBEDTLS_CTR_DRBG_C

#define MBEDTLS_BIGNUM_C
#define MBEDTLS_MPI_WINDOW_SIZE 4
#define MBEDTLS_GENPRIME
#define MBEDTLS_OID_C
#define MBEDTLS_RSA_C
#define MBEDTLS_PKCS1_V15
#define MBEDTLS_PKCS1_V21

#define MBEDTLS_MD_C
#define MBEDTLS_SHA1_C
#define MBEDTLS_SHA256_C
#define MBEDTLS_SHA256_SMALLER
#define MBEDTLS_SHA512_C

#include "mbedtls/check_config.h"

#endif
