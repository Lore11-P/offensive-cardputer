#pragma once
// Host stub: SHA-256, implemented in protocol_host.cpp and self-checked there
// against the NIST "abc" / "" digests before any test relies on it.

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

int mbedtls_sha256(const unsigned char* input, size_t ilen, unsigned char output[32], int is224);

#ifdef __cplusplus
}
#endif
