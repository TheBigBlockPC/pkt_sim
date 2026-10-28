// pkt_crypto.h — Twofish-128/EAX backed by Libgcrypt loaded via dlopen.
//
// Mirrors the Python ctypes binding in pkt_viewer/crypto.py: no cipher or
// authentication primitive is implemented here, and no Libgcrypt dev package is
// required (only the runtime libgcrypt.so.20). The key and nonce are the fixed
// values documented in PTRE/file-format.md.

#pragma once

#include <cstdint>
#include <stdexcept>
#include <string>
#include <vector>

namespace pkt {

class CryptoUnavailable : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};
class AuthenticationError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

class TwofishEAX {
public:
    TwofishEAX();
    ~TwofishEAX();

    // envelope = ciphertext || 16-byte tag. Returns the authenticated plaintext
    // or throws AuthenticationError if the tag does not verify.
    std::vector<uint8_t> decrypt(const std::vector<uint8_t>& envelope) const;

    static const uint8_t KEY[16];
    static const uint8_t NONCE[16];

private:
    // gcrypt function pointers, resolved at construction.
    struct Gcrypt {
        void* lib = nullptr;
        const char* (*check_version)(const char*) = nullptr;
        const char* (*strerror)(unsigned int) = nullptr;
        int (*map_name)(const char*) = nullptr;
        unsigned int (*cipher_open)(void** out, int algo, int mode, unsigned int flags) = nullptr;
        void (*cipher_close)(void* h) = nullptr;
        unsigned int (*cipher_setkey)(void* h, const void* key, size_t len) = nullptr;
        unsigned int (*cipher_setiv)(void* h, const void* iv, size_t len) = nullptr;
        unsigned int (*cipher_decrypt)(void* h, void* out, size_t outlen, const void* in, size_t inlen) = nullptr;
        unsigned int (*cipher_checktag)(void* h, const void* tag, size_t len) = nullptr;
    } g_;
    void check_(unsigned int rc) const;
};

} // namespace pkt
