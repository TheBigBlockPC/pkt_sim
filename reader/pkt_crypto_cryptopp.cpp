#include "pkt_crypto.h"

#include <cryptopp/eax.h>
#include <cryptopp/twofish.h>

namespace pkt {

const uint8_t TwofishEAX::KEY[16] = {
    0x89, 0x89, 0x89, 0x89, 0x89, 0x89, 0x89, 0x89,
    0x89, 0x89, 0x89, 0x89, 0x89, 0x89, 0x89, 0x89};
const uint8_t TwofishEAX::NONCE[16] = {
    0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x10,
    0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x10};

TwofishEAX::TwofishEAX() = default;
TwofishEAX::~TwofishEAX() = default;

std::vector<uint8_t> TwofishEAX::decrypt(const std::vector<uint8_t>& envelope) const {
    if (envelope.size() < 16)
        throw AuthenticationError("Missing EAX authentication tag.");
    const size_t size = envelope.size() - 16;
    // Use a valid output pointer even for a tag-only (empty) message.
    std::vector<uint8_t> plaintext(size ? size : 1);
    try {
        CryptoPP::EAX<CryptoPP::Twofish>::Decryption cipher;
        cipher.SetKeyWithIV(KEY, sizeof(KEY), NONCE, sizeof(NONCE));
        cipher.ProcessData(plaintext.data(), envelope.data(), size);
        if (!cipher.TruncatedVerify(envelope.data() + size, 16))
            throw AuthenticationError("The modern PKT authentication tag did not verify.");
    } catch (const CryptoPP::Exception& error) {
        throw CryptoUnavailable(std::string("Crypto++: ") + error.what());
    }
    plaintext.resize(size);
    return plaintext;
}

} // namespace pkt
