// Portable SHA-256 (FIPS 180-4), used for package and file integrity on both
// the device and host tests.
#pragma once

#include <stddef.h>
#include <stdint.h>

#if defined(ARDUINO_ARCH_ESP32)
#include <mbedtls/sha256.h>  // uses the ESP32-C6 SHA accelerator
#define DESK_SHA_MBEDTLS 1
#endif

namespace desk {

class Sha256 {
public:
#if DESK_SHA_MBEDTLS
    Sha256() { mbedtls_sha256_init(&ctx_), mbedtls_sha256_starts(&ctx_, 0); }
    ~Sha256() { mbedtls_sha256_free(&ctx_); }
    Sha256(const Sha256 &o) { mbedtls_sha256_init(&ctx_), mbedtls_sha256_clone(&ctx_, &o.ctx_); }
    Sha256 &operator=(const Sha256 &o) {
        if (this != &o) mbedtls_sha256_clone(&ctx_, &o.ctx_);
        return *this;
    }
#else
    Sha256() { reset(); }
#endif
    void reset();
    void update(const void *data, size_t len);
    void finish(uint8_t out[32]);

private:
#if DESK_SHA_MBEDTLS
    mbedtls_sha256_context ctx_;
#else
    void block(const uint8_t *p);
    uint32_t h_[8];
    uint64_t bits_;
    uint8_t buf_[64];
    size_t used_;
#endif
};

void toHex(const uint8_t *data, size_t n, char *out);  // out: 2n+1 bytes
bool fromHex(const char *hex, uint8_t *out, size_t n);  // exactly 2n hex chars

}  // namespace desk
