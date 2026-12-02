/* Switch 2 (libounce): mbedtls without sockets, its own timing and the
 * platform's entropy, which it does not know there. */
#undef MBEDTLS_NET_C
#undef MBEDTLS_TIMING_C
#define MBEDTLS_NO_PLATFORM_ENTROPY
#define MBEDTLS_PLATFORM_MS_TIME_ALT
