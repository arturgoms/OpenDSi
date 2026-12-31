// BearSSL SHA-256, already vendored by OpenDSi. Only placement annotations are added.
#include "../../../third_party/bearssl/inc/bearssl_hash.h"
#ifdef __arm__
#define SHA_COLD __attribute__((noinline, section(".latez")))
#else
#define SHA_COLD
#endif
SHA_COLD void br_sha2small_round(const unsigned char *, uint32_t *);
SHA_COLD static void sha2small_update(br_sha224_context *, const void *, size_t);
SHA_COLD static void sha2small_out(const br_sha224_context *, void *, int);
SHA_COLD void br_sha224_init(br_sha224_context *);
SHA_COLD void br_sha224_update(br_sha224_context *, const void *, size_t);
SHA_COLD void br_sha224_out(const br_sha224_context *, void *);
SHA_COLD uint64_t br_sha224_state(const br_sha224_context *, void *);
SHA_COLD void br_sha224_set_state(br_sha224_context *, const void *, uint64_t);
SHA_COLD void br_sha256_init(br_sha256_context *);
SHA_COLD void br_sha256_out(const br_sha256_context *, void *);
#include "../../../third_party/bearssl/src/sha2small.c"
SHA_COLD void br_range_dec32be(uint32_t *, size_t, const void *);
SHA_COLD void br_range_enc32be(void *, const uint32_t *, size_t);
#include "../../../third_party/bearssl/src/dec32be.c"
#include "../../../third_party/bearssl/src/enc32be.c"
