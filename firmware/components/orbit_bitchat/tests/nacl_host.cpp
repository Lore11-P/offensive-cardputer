













#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

extern "C" {
#include "tweetnacl.h"
}



extern "C" void randombytes(unsigned char* p, unsigned long long n) {
    std::memset(p, 0, static_cast<size_t>(n));
}

static std::vector<unsigned char> fromHex(const char* s) {
    std::vector<unsigned char> out;
    if (!s) return out;
    size_t n = std::strlen(s);
    if (n % 2) return {};
    auto nibble = [](char c) -> int {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        return -1;
    };
    for (size_t i = 0; i < n; i += 2) {
        int hi = nibble(s[i]), lo = nibble(s[i + 1]);
        if (hi < 0 || lo < 0) return {};
        out.push_back(static_cast<unsigned char>((hi << 4) | lo));
    }
    return out;
}

static void printHex(const unsigned char* p, size_t n) {
    static const char* d = "0123456789abcdef";
    std::string s;
    s.reserve(n * 2);
    for (size_t i = 0; i < n; i++) {
        s.push_back(d[p[i] >> 4]);
        s.push_back(d[p[i] & 0x0f]);
    }
    std::printf("%s\n", s.c_str());
}

int main(int argc, char** argv) {
    if (argc < 3) {
        std::fprintf(stderr, "usage: nacl_host peerid|sign|open ...\n");
        return 2;
    }
    const std::string cmd = argv[1];

#ifdef HAVE_SHA256
    
    
    if (cmd == "peerid") {
        auto pub = fromHex(argv[2]);
        if (pub.size() != 32) {
            std::fprintf(stderr, "peerid: need 32-byte key hex\n");
            return 2;
        }
        unsigned char hash[crypto_hash_sha256_BYTES];
        crypto_hash_sha256_tweet(hash, pub.data(), 32);
        printHex(hash, 8);  
        return 0;
    }
#endif

    if (cmd == "sign") {
        if (argc < 4) return 2;
        auto sk = fromHex(argv[2]);
        auto msg = fromHex(argv[3]);
        if (sk.size() != 64) {
            std::fprintf(stderr, "sign: need 64-byte secret key hex (seed||pub)\n");
            return 2;
        }
        std::vector<unsigned char> sm(msg.size() + 64);
        unsigned long long smlen = 0;
        int rc = crypto_sign_ed25519_tweet(sm.data(), &smlen, msg.data(),
                                           msg.size(), sk.data());
        if (rc != 0) {
            std::fprintf(stderr, "sign: tweetnacl error %d\n", rc);
            return 1;
        }
        printHex(sm.data(), 64);  
        return 0;
    }

    if (cmd == "open") {
        if (argc < 5) return 2;
        auto pk = fromHex(argv[2]);
        auto msg = fromHex(argv[3]);
        auto sig = fromHex(argv[4]);
        if (pk.size() != 32 || sig.size() != 64) {
            std::fprintf(stderr, "open: need 32-byte key and 64-byte signature\n");
            return 2;
        }
        std::vector<unsigned char> sm(sig);
        sm.insert(sm.end(), msg.begin(), msg.end());
        std::vector<unsigned char> m(sm.size());
        unsigned long long mlen = 0;
        int rc = crypto_sign_ed25519_tweet_open(m.data(), &mlen, sm.data(),
                                                sm.size(), pk.data());
        if (rc != 0 || mlen != msg.size() ||
            std::memcmp(m.data(), msg.data(), msg.size()) != 0) {
            std::printf("BAD\n");
            return 1;
        }
        std::printf("OK\n");
        return 0;
    }

    std::fprintf(stderr, "unknown command: %s\n", cmd.c_str());
    return 2;
}
