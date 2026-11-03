#include "pkt_crypto.h"

#ifdef _WIN32
#include <windows.h>
#else
#include <dlfcn.h>
#endif
#include <cstdlib>

namespace pkt {
namespace {
void* load_library(const char* path) {
#ifdef _WIN32
    return reinterpret_cast<void*>(LoadLibraryA(path));
#else
    return dlopen(path,RTLD_NOW|RTLD_LOCAL);
#endif
}
void close_library(void* library) {
#ifdef _WIN32
    FreeLibrary(static_cast<HMODULE>(library));
#else
    dlclose(library);
#endif
}
void* library_symbol(void* library,const char* name) {
#ifdef _WIN32
    return reinterpret_cast<void*>(GetProcAddress(static_cast<HMODULE>(library),name));
#else
    return dlsym(library,name);
#endif
}
std::string library_error() {
#ifdef _WIN32
    return "Windows error "+std::to_string(GetLastError());
#else
    const char* error=dlerror();return error?error:"dynamic loader failed";
#endif
}
}

const uint8_t TwofishEAX::KEY[16] = {
    0x89, 0x89, 0x89, 0x89, 0x89, 0x89, 0x89, 0x89,
    0x89, 0x89, 0x89, 0x89, 0x89, 0x89, 0x89, 0x89};
const uint8_t TwofishEAX::NONCE[16] = {
    0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x10,
    0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x10};

TwofishEAX::TwofishEAX() {
    // Library search order: explicit override, then the common runtime sonames.
    // macOS also needs the absolute Homebrew paths: they are not on dyld's
    // default search path, so a bare soname would not resolve.
    const char* override_ = std::getenv("PKT_LIBGCRYPT");
    const char* candidates[] = {override_,
#ifdef _WIN32
        "libgcrypt-20.dll", "libgcrypt.dll",
#elif defined(__APPLE__)
        "libgcrypt.20.dylib", "libgcrypt.dylib",
        "/opt/homebrew/lib/libgcrypt.20.dylib", "/opt/homebrew/lib/libgcrypt.dylib",
        "/usr/local/lib/libgcrypt.20.dylib", "/usr/local/lib/libgcrypt.dylib",
#else
        "libgcrypt.so.20", "libgcrypt.so",
#endif
        nullptr};
    for (int i = (override_ ? 0 : 1); candidates[i]; ++i) {
        g_.lib = load_library(candidates[i]);
        if (g_.lib)
            break;
    }
    if (!g_.lib) {
        throw CryptoUnavailable(
            std::string("Modern PKT files require Libgcrypt 1.8+. Provide its runtime library or set "
                        "PKT_LIBGCRYPT to the library path. (") +
            library_error() + ")");
    }
    auto sym = [&](const char* name, void** slot) {
        void* p = library_symbol(g_.lib, name);
        if (!p) {
            std::string msg = std::string("Libgcrypt does not expose '") + name + "'";
            msg += ": " + library_error();
            throw CryptoUnavailable(msg);
        }
        *slot = p;
    };
    try {
        sym("gcry_check_version", (void**)&g_.check_version);
        sym("gcry_strerror", (void**)&g_.strerror);
        sym("gcry_cipher_map_name", (void**)&g_.map_name);
        sym("gcry_cipher_open", (void**)&g_.cipher_open);
        sym("gcry_cipher_close", (void**)&g_.cipher_close);
        sym("gcry_cipher_setkey", (void**)&g_.cipher_setkey);
        sym("gcry_cipher_setiv", (void**)&g_.cipher_setiv);
        sym("gcry_cipher_decrypt", (void**)&g_.cipher_decrypt);
        sym("gcry_cipher_checktag", (void**)&g_.cipher_checktag);
        if (!g_.check_version("1.8.0"))
            throw CryptoUnavailable("Libgcrypt 1.8 or newer is required for EAX mode.");
    } catch (...) {
        close_library(g_.lib);g_.lib=nullptr;throw;
    }
}

TwofishEAX::~TwofishEAX() {
    if (g_.lib)
        close_library(g_.lib);
}

void TwofishEAX::check_(unsigned int rc) const {
    if (rc)
        throw CryptoUnavailable(
            std::string("Libgcrypt: ") + (g_.strerror ? g_.strerror(rc) : "unknown error"));
}

std::vector<uint8_t> TwofishEAX::decrypt(const std::vector<uint8_t>& envelope) const {
    if (envelope.size() < 16)
        throw AuthenticationError("Missing EAX authentication tag.");
    const size_t ct_len = envelope.size() - 16;
    const uint8_t* ciphertext = envelope.data();
    const uint8_t* tag = envelope.data() + ct_len;

    void* handle = nullptr;
    // GCRY_CIPHER_MODE_EAX == 14 (public Libgcrypt API enum).
    check_(g_.cipher_open(&handle, g_.map_name("TWOFISH128"), 14, 0));
    if (!handle)
        throw CryptoUnavailable("gcry_cipher_open returned no handle.");
    std::vector<uint8_t> plaintext;
    try {
        check_(g_.cipher_setkey(handle, KEY, sizeof(KEY)));
        check_(g_.cipher_setiv(handle, NONCE, sizeof(NONCE)));
        plaintext.assign(ct_len, 0);
        check_(g_.cipher_decrypt(handle, plaintext.data(), ct_len, ciphertext, ct_len));
        if (g_.cipher_checktag(handle, tag, 16))
            throw AuthenticationError("The modern PKT authentication tag did not verify.");
        g_.cipher_close(handle);
        return plaintext;
    } catch (...) {
        g_.cipher_close(handle);
        throw;
    }
}

} // namespace pkt
