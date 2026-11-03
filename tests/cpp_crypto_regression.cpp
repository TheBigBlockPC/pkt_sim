#include "pkt_crypto.h"

#include <iostream>

namespace {
std::vector<uint8_t> unhex(const std::string& text) {
    std::vector<uint8_t> bytes;
    for (size_t i = 0; i < text.size(); i += 2)
        bytes.push_back(static_cast<uint8_t>(std::stoul(text.substr(i, 2), nullptr, 16)));
    return bytes;
}
void rejects(pkt::TwofishEAX& cipher, const std::vector<uint8_t>& envelope) {
    try {
        cipher.decrypt(envelope);
    } catch (const pkt::AuthenticationError&) {
        return;
    }
    throw std::runtime_error("Unauthenticated envelope was accepted");
}
}

int main() {
    try {
        // Independent Libgcrypt 1.10 vectors using the PTRE key/nonce, no AAD,
        // and plaintext bytes 0..N-1. Cover empty, short and block boundaries.
        const char* vectors[] = {
            "88f98d6e5ae14558bfd229c85f2e82e3",
            "ebb61da3d7ba3f64d559e807bc1c185ae5",
            "ebf7f10fc145bc6c8a7d23406fb8421ed8acde061654d45ceb3c5ab0cc38fa",
            "ebf7f10fc145bc6c8a7d23406fb842ced205e2c5e2701e8ccb6f7bf2f85c089d",
            "ebf7f10fc145bc6c8a7d23406fb842ce6fac5fc07fd3bb634a4b9b3e263f1e5614",
            "ebf7f10fc145bc6c8a7d23406fb842ce6f25115c2663d04ab4ee4cbc10f93d7c843d536aa50c947b68a8caa821f9c429426635ec66badca74360550a3e70d57eacd8b1d3ae5407507227071f1fc3ad"
        };
        pkt::TwofishEAX cipher;
        for (const char* vector : vectors) {
            auto envelope = unhex(vector);
            auto plaintext = cipher.decrypt(envelope);
            if (plaintext.size() != envelope.size() - 16)
                throw std::runtime_error("Wrong plaintext length");
            for (size_t i = 0; i < plaintext.size(); ++i)
                if (plaintext[i] != i)
                    throw std::runtime_error("Twofish/EAX vector mismatch");
            // Every tag byte must be checked, not just a prefix of the tag.
            for (size_t i = envelope.size() - 16; i < envelope.size(); ++i) {
                auto corrupt = envelope;
                corrupt[i] ^= 1;
                rejects(cipher, corrupt);
            }
            if (envelope.size() > 16) {
                envelope[0] ^= 1;
                rejects(cipher, envelope);
            }
        }
        for (size_t size = 0; size < 16; ++size)
            rejects(cipher, std::vector<uint8_t>(size));
        std::cout << "Twofish/EAX vectors and authentication checks passed\n";
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
