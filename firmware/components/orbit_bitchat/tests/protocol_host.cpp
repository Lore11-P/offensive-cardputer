// Host harness for BitchatProtocol.cpp: runs the real protocol code with
// ESP-IDF, NVS and FreeRTOS stubbed out, so packet bugs show up before the
// device is flashed.
//
//   protocol_host selftest          internal assertions, exit 1 on failure
//   protocol_host build             prints a signed announce + message (hex)
//   protocol_host feed <hex>        ACCEPT/REJECT one packet via parseIncoming
//
// Printed keys let verify_packet.py authenticate what the firmware produced:

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include <orbit_bitchat/BitchatProtocol.h>

extern "C" {
#include "tweetnacl.h"
}

#include "stubs/esp_err.h"
#include "stubs/esp_random.h"
#include "stubs/esp_timer.h"
#include "stubs/mbedtls/sha256.h"
#include "stubs/nvs.h"
#include "stubs/nvs_flash.h"

// ---------------------------------------------------------------- stubs
namespace {
uint8_t g_rng = 0x42;
int64_t g_uptimeUs = 5'000'000;  // 5 s after boot, no RTC
int g_failures = 0;
}  // namespace

extern "C" void esp_fill_random(void* buf, size_t len) {
    uint8_t* p = static_cast<uint8_t*>(buf);
    for (size_t i = 0; i < len; ++i) {
        g_rng = static_cast<uint8_t>(g_rng * 167u + 13u);
        p[i] = g_rng;
    }
}

extern "C" int64_t esp_timer_get_time(void) { return g_uptimeUs; }

extern "C" const char* esp_err_to_name(esp_err_t code) {
    (void)code;
    return "stub";
}

extern "C" esp_err_t nvs_flash_init(void) { return ESP_OK; }
extern "C" esp_err_t nvs_open(const char*, nvs_open_mode_t, nvs_handle_t* out) {
    if (out) *out = 0;
    return ESP_ERR_NVS_NOT_FOUND;
}
extern "C" void nvs_close(nvs_handle_t) {}
extern "C" esp_err_t nvs_get_blob(nvs_handle_t, const char*, void*, size_t*) {
    return ESP_ERR_NVS_NOT_FOUND;
}
extern "C" esp_err_t nvs_set_blob(nvs_handle_t, const char*, const void*, size_t) { return ESP_OK; }
extern "C" esp_err_t nvs_get_str(nvs_handle_t, const char*, char*, size_t*) {
    return ESP_ERR_NVS_NOT_FOUND;
}
extern "C" esp_err_t nvs_set_str(nvs_handle_t, const char*, const char*) { return ESP_OK; }
extern "C" esp_err_t nvs_commit(nvs_handle_t) { return ESP_OK; }

// ---- SHA-256 (only the peerID derivation needs it) -----------------------
namespace {
const uint32_t kK[64] = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
    0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
    0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
    0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
    0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
    0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
    0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
    0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2,
};

inline uint32_t rotr(uint32_t x, int n) { return (x >> n) | (x << (32 - n)); }

void sha256Block(uint32_t h[8], const uint8_t block[64]) {
    uint32_t w[64];
    for (int i = 0; i < 16; ++i) {
        w[i] = (uint32_t(block[i * 4]) << 24) | (uint32_t(block[i * 4 + 1]) << 16) |
               (uint32_t(block[i * 4 + 2]) << 8) | uint32_t(block[i * 4 + 3]);
    }
    for (int i = 16; i < 64; ++i) {
        const uint32_t s0 = rotr(w[i - 15], 7) ^ rotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
        const uint32_t s1 = rotr(w[i - 2], 17) ^ rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    uint32_t a = h[0], b = h[1], c = h[2], d = h[3];
    uint32_t e = h[4], f = h[5], g = h[6], hh = h[7];
    for (int i = 0; i < 64; ++i) {
        const uint32_t s1 = rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25);
        const uint32_t ch = (e & f) ^ (~e & g);
        const uint32_t t1 = hh + s1 + ch + kK[i] + w[i];
        const uint32_t s0 = rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22);
        const uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
        const uint32_t t2 = s0 + maj;
        hh = g; g = f; f = e; e = d + t1; d = c; c = b; b = a; a = t1 + t2;
    }
    h[0] += a; h[1] += b; h[2] += c; h[3] += d;
    h[4] += e; h[5] += f; h[6] += g; h[7] += hh;
}
}  // namespace

extern "C" int mbedtls_sha256(const unsigned char* input, size_t ilen, unsigned char output[32],
                              int is224) {
    if (is224) return -1;  // BitChat only uses SHA-256
    uint32_t h[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
                     0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    size_t i = 0;
    for (; i + 64 <= ilen; i += 64) sha256Block(h, input + i);
    uint8_t tail[128] = {};
    const size_t rest = ilen - i;
    if (rest) std::memcpy(tail, input + i, rest);
    tail[rest] = 0x80;
    const size_t tailLen = (rest + 1 + 8 <= 64) ? 64 : 128;
    const uint64_t bits = static_cast<uint64_t>(ilen) * 8;
    for (int k = 0; k < 8; ++k) {
        tail[tailLen - 1 - k] = static_cast<uint8_t>(bits >> (8 * k));
    }
    sha256Block(h, tail);
    if (tailLen == 128) sha256Block(h, tail + 64);
    for (int k = 0; k < 8; ++k) {
        output[k * 4] = static_cast<uint8_t>(h[k] >> 24);
        output[k * 4 + 1] = static_cast<uint8_t>(h[k] >> 16);
        output[k * 4 + 2] = static_cast<uint8_t>(h[k] >> 8);
        output[k * 4 + 3] = static_cast<uint8_t>(h[k]);
    }
    return 0;
}

// ---------------------------------------------------------------- helpers
namespace {

using namespace orbit_bitchat;

std::string toHex(const uint8_t* p, size_t n) {
    static const char* d = "0123456789abcdef";
    std::string s;
    s.reserve(n * 2);
    for (size_t i = 0; i < n; ++i) {
        s.push_back(d[p[i] >> 4]);
        s.push_back(d[p[i] & 0x0f]);
    }
    return s;
}

std::vector<uint8_t> fromHex(const char* s) {
    std::vector<uint8_t> out;
    if (!s) return out;
    const size_t n = std::strlen(s);
    if (n % 2) return {};
    auto nib = [](char c) -> int {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        return -1;
    };
    for (size_t i = 0; i < n; i += 2) {
        const int hi = nib(s[i]), lo = nib(s[i + 1]);
        if (hi < 0 || lo < 0) return {};
        out.push_back(static_cast<uint8_t>((hi << 4) | lo));
    }
    return out;
}

void check(bool ok, const char* name, const char* detail = "") {
    if (ok) {
        std::printf("PASS %s\n", name);
    } else {
        std::printf("FAIL %s %s\n", name, detail);
        ++g_failures;
    }
}

Identity makeIdentity(const char* nickname) {
    Identity id{};
    esp_fill_random(id.noisePriv, sizeof(id.noisePriv));
    crypto_scalarmult_base(id.noisePub, id.noisePriv);
    uint8_t pk[32];
    crypto_sign_ed25519_tweet_keypair(pk, id.signPriv);
    std::memcpy(id.signPub, pk, 32);
    uint8_t digest[32];
    mbedtls_sha256(id.noisePub, 32, digest, 0);
    std::memcpy(id.peerId, digest, 8);
    std::snprintf(id.nickname, sizeof(id.nickname), "%s", nickname);
    return id;
}

// Mirrors the official signing-preimage padding rule (TTL=0, no signature).
size_t signingPreimageSize(size_t n) {
    const size_t total = n + 16;
    size_t block = n;
    if (total <= 256) block = 256;
    else if (total <= 512) block = 512;
    else if (total <= 1024) block = 1024;
    else if (total <= 2048) block = 2048;
    const size_t pad = block - n;
    return (pad >= 1 && pad <= 255) ? block : n;
}

void appendHeader(std::vector<uint8_t>& out, uint8_t type, uint8_t ttl, uint64_t ts,
                  uint8_t flags, size_t payloadLen) {
    out.push_back(1);
    out.push_back(type);
    out.push_back(ttl);
    for (int i = 7; i >= 0; --i) out.push_back(static_cast<uint8_t>(ts >> (8 * i)));
    out.push_back(flags);
    out.push_back(static_cast<uint8_t>(payloadLen >> 8));
    out.push_back(static_cast<uint8_t>(payloadLen));
}

// Builds a signed MESSAGE whose payload is [u16 original size][raw DEFLATE].
std::vector<uint8_t> makeCompressedMessage(const Identity& id, size_t originalLen,
                                           const std::vector<uint8_t>& deflate) {
    std::vector<uint8_t> payload;
    payload.push_back(static_cast<uint8_t>(originalLen >> 8));
    payload.push_back(static_cast<uint8_t>(originalLen));
    payload.insert(payload.end(), deflate.begin(), deflate.end());

    const uint64_t ts = nowMs();
    const size_t unsignedLen = 14 + 8 + 8 + payload.size();
    std::vector<uint8_t> preimage;
    appendHeader(preimage, 0x02, 0, ts, 0x05, payload.size());
    preimage.insert(preimage.end(), id.peerId, id.peerId + 8);
    preimage.insert(preimage.end(), kBroadcastId, kBroadcastId + 8);
    preimage.insert(preimage.end(), payload.begin(), payload.end());
    const size_t preimageLen = signingPreimageSize(preimage.size());
    if (preimageLen > preimage.size()) {
        preimage.resize(preimageLen, static_cast<uint8_t>(preimageLen - preimage.size()));
    }

    std::vector<uint8_t> signedMessage(preimageLen + 64);
    unsigned long long signedLen = 0;
    if (crypto_sign_ed25519_tweet(signedMessage.data(), &signedLen, preimage.data(),
                                  preimage.size(), id.signPriv) != 0) {
        return {};
    }

    std::vector<uint8_t> packet;
    appendHeader(packet, 0x02, 7, ts, 0x07, payload.size());
    packet.insert(packet.end(), id.peerId, id.peerId + 8);
    packet.insert(packet.end(), kBroadcastId, kBroadcastId + 8);
    packet.insert(packet.end(), payload.begin(), payload.end());
    packet.insert(packet.end(), signedMessage.begin(), signedMessage.begin() + 64);
    return packet;
}

}  // namespace

// ---------------------------------------------------------------- commands
static int cmdSelftest() {
    // The SHA-256 stub is a dependency of peerID, so prove it first.
    uint8_t digest[32];
    mbedtls_sha256(reinterpret_cast<const uint8_t*>("abc"), 3, digest, 0);
    check(toHex(digest, 32) ==
              "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad",
          "stub sha256(\"abc\")");
    mbedtls_sha256(nullptr, 0, digest, 0);
    check(toHex(digest, 32) ==
              "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855",
          "stub sha256(\"\")");

    const Identity id = makeIdentity("ORBIT");

    uint8_t announce[kMaxPacket];
    size_t announceLen = 0;
    check(buildAnnounce(id, announce, sizeof(announce), &announceLen), "buildAnnounce returns true");
    check(announceLen == 161, "announce is the unpadded 161-byte BLE frame");
    check(announceLen <= kMaxPacket, "announce fits kMaxPacket");

    Incoming in;
    check(parseIncoming(announce, announceLen, &in), "parseIncoming accepts our announce");
    check(in.isAnnounce, "parsed packet is flagged as announce");
    check(std::memcmp(in.senderId, id.peerId, 8) == 0, "senderId round-trips");
    check(std::memcmp(in.senderNoisePub, id.noisePub, 32) == 0, "noise public key round-trips");
    check(std::strcmp(in.nickname, "ORBIT") == 0, "nickname round-trips");
    check(std::strcmp(peerNickname(id.peerId), "ORBIT") == 0, "peerNickname caches the nickname");

    uint8_t message[kMaxPacket];
    size_t messageLen = 0;
    check(buildMessage(id, "hello mesh", message, sizeof(message), &messageLen),
          "buildMessage returns true");
    Incoming msg;
    check(parseIncoming(message, messageLen, &msg), "parseIncoming accepts our message");
    check(std::strcmp(msg.text, "hello mesh") == 0, "message text round-trips");
    check(msg.hasText, "message sets hasText");

    std::string maxText(80, 'X');
    check(buildMessage(id, maxText.c_str(), message, sizeof(message), &messageLen),
          "80-byte message builds");
    check(messageLen == 174, "80-byte message is the unpadded 174-byte BLE frame");
    check(parseIncoming(message, messageLen, &msg), "80-byte message parses");
    check(std::strlen(msg.text) == 80, "80-byte message keeps all bytes");

    std::string overText(81, 'X');
    check(!buildMessage(id, overText.c_str(), message, sizeof(message), &messageLen),
          "81-byte message is refused by the builder");
    check(!buildMessage(id, "", message, sizeof(message), &messageLen),
          "empty message is refused");

    // Compressed input: [u16 original size][raw DEFLATE]. This stored block is
    // a valid RFC 1951 stream and needs no zlib on the host.
    const std::string compressedText = "hello compressed mesh";
    std::vector<uint8_t> deflate = {0x01, 0x15, 0x00, 0xea, 0xff};
    deflate.insert(deflate.end(), compressedText.begin(), compressedText.end());
    const std::vector<uint8_t> compressed =
        makeCompressedMessage(id, compressedText.size(), deflate);
    check(!compressed.empty(), "compressed message built");
    check(parseIncoming(compressed.data(), compressed.size(), &msg),
          "compressed message parses (raw DEFLATE)");
    check(msg.hasText && msg.text == compressedText, "compressed message text inflated");

    std::vector<uint8_t> badCompressed = compressed;
    badCompressed[30] = 0x01;  // original-size high byte no longer matches
    check(!parseIncoming(badCompressed.data(), badCompressed.size(), &msg),
          "compressed message with wrong original size is rejected");

    // FRAGMENT (0x20): unsigned transport slice. The reassembled inner packet
    // is what carries the signature; the slice header must round-trip.
    {
        const uint8_t fragPayload = 13 + 5;
        std::vector<uint8_t> frag(14 + 8 + fragPayload, 0);
        frag[0] = 1;
        frag[1] = 0x20;
        frag[2] = 7;
        const uint64_t ts = nowMs();
        for (int i = 0; i < 8; ++i) {
            frag[3 + i] = static_cast<uint8_t>(ts >> (56 - i * 8));
        }
        frag[11] = 0;
        frag[12] = 0;
        frag[13] = fragPayload;
        std::memcpy(frag.data() + 14, id.peerId, 8);
        uint8_t* p = frag.data() + 22;
        for (int i = 0; i < 8; ++i) {
            p[i] = static_cast<uint8_t>(0xA0 + i);
        }
        p[8] = 0;
        p[9] = 0;
        p[10] = 0;
        p[11] = 1;
        p[12] = 0x22;
        std::memcpy(p + 13, "hello", 5);
        Incoming fragIn;
        check(parseIncoming(frag.data(), frag.size(), &fragIn), "fragment parses");
        check(fragIn.isFragment && fragIn.fragmentTotal == 1 &&
                  fragIn.fragmentIndex == 0 && fragIn.fragmentLen == 5,
              "fragment header fields");
        check(std::memcmp(fragIn.fragmentData, "hello", 5) == 0, "fragment data");
    }

    // Corrupted signature: flip a signature byte (last 64 bytes, no padding).
    std::vector<uint8_t> tampered(announce, announce + announceLen);
    const size_t sigOffset = 14 + 8 + ((announce[11] & 0x01) ? 8 : 0) +
                             ((announce[12] << 8) | announce[13]);
    tampered[sigOffset + 63] ^= 0x01;
    check(!parseIncoming(tampered.data(), tampered.size(), &in),
          "tampered announce signature is rejected");

    // Wrong peerID inside an otherwise well-formed announce.
    std::vector<uint8_t> spoofed(announce, announce + announceLen);
    spoofed[14] ^= 0xff;  // first sender byte
    check(!parseIncoming(spoofed.data(), spoofed.size(), &in),
          "announce with a spoofed peerID is rejected");

    std::vector<uint8_t> truncated(announce, announce + 21);
    check(!parseIncoming(truncated.data(), truncated.size(), &in),
          "21-byte packet is rejected");

    std::vector<uint8_t> badVersion(announce, announce + announceLen);
    badVersion[0] = 2;
    check(!parseIncoming(badVersion.data(), badVersion.size(), &in),
          "v2 packet is rejected");

    std::vector<uint8_t> badType(announce, announce + announceLen);
    badType[1] = 0x10;  // NOISE_HANDSHAKE
    check(!parseIncoming(badType.data(), badType.size(), &in),
          "unsupported type is rejected");

    std::printf("%s\n", g_failures ? "SELFTEST FAIL" : "SELFTEST OK");
    return g_failures ? 1 : 0;
}

static void printPacket(const char* label, const uint8_t* data, size_t len) {
    std::printf("%s %s\n", label, toHex(data, len).c_str());
}

static int cmdBuild() {
    const Identity id = makeIdentity("ORBIT");
    uint8_t packet[kMaxPacket];
    size_t len = 0;

    std::printf("PEERID %s\n", toHex(id.peerId, 8).c_str());
    std::printf("NOISE_PUB %s\n", toHex(id.noisePub, 32).c_str());
    std::printf("SIGN_PUB %s\n", toHex(id.signPub, 32).c_str());

    if (!buildAnnounce(id, packet, sizeof(packet), &len)) return 1;
    printPacket("ANNOUNCE", packet, len);

    if (!buildMessage(id, "hello from orbit", packet, sizeof(packet), &len)) return 1;
    printPacket("MESSAGE", packet, len);

    if (!buildMessage(id, std::string(80, 'X').c_str(), packet, sizeof(packet), &len)) return 1;
    printPacket("MESSAGE_80", packet, len);
    return 0;
}

static int cmdFeed(const char* hex) {
    const std::vector<uint8_t> data = fromHex(hex);
    if (data.empty()) {
        std::printf("REJECT bad-hex\n");
        return 1;
    }
    Incoming in;
    const bool ok = parseIncoming(data.data(), data.size(), &in);
    if (ok) {
        std::printf("ACCEPT type=0x%02x len=%zu nick='%s' text='%s' hasText=%d\n", in.type,
                    data.size(), in.nickname, in.text, in.hasText ? 1 : 0);
    } else {
        std::printf("REJECT len=%zu\n", data.size());
    }
    return ok ? 0 : 1;
}

int main(int argc, char** argv) {
    if (argc < 2) {
        std::fprintf(stderr, "usage: protocol_host selftest|build|feed <hex>\n");
        return 2;
    }
    const std::string cmd = argv[1];
    if (cmd == "selftest") return cmdSelftest();
    if (cmd == "build") return cmdBuild();
    if (cmd == "feed" && argc >= 3) return cmdFeed(argv[2]);
    std::fprintf(stderr, "unknown command: %s\n", cmd.c_str());
    return 2;
}
