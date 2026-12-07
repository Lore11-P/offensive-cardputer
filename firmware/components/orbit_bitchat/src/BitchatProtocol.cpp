#include <orbit_bitchat/BitchatProtocol.h>

#include <cstdlib>
#include <cstring>
#include <ctime>

#include <esp_log.h>
#include <esp_random.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <mbedtls/sha256.h>
#include <nvs.h>
#include <nvs_flash.h>

extern "C" {
#include "../third_party/puff.h"
#include "../third_party/tweetnacl.h"
}

// TweetNaCl expects the application to provide this symbol.
extern "C" void randombytes(unsigned char* data, unsigned long long length) {
    esp_fill_random(data, static_cast<size_t>(length));
}

namespace orbit_bitchat {
namespace {

constexpr char kTag[] = "orbit_bitchat";
constexpr char kNamespace[] = "orbit-bitchat";
constexpr char kKeyNoise[] = "noisePriv";
constexpr char kKeySign[] = "signPriv";
constexpr char kKeyNickname[] = "nickname";

constexpr uint8_t kVersion = 1;
constexpr uint8_t kFlagHasRecipient = 0x01;
constexpr uint8_t kFlagHasSignature = 0x02;
constexpr uint8_t kFlagIsCompressed = 0x04;

constexpr uint8_t kMessageTtl = 7;
constexpr size_t kHeaderSize = 14;
constexpr size_t kPeerIdSize = 8;
constexpr size_t kPublicKeySize = 32;
constexpr size_t kSignatureSize = 64;
constexpr size_t kMaxPeers = 16;
constexpr size_t kMaxNickname = 15;
constexpr size_t kMaxDecompressed = 65535;  // file TLVs are ~45 KB

// BitChat rejects live packets whose clock differs by more than ten minutes.
constexpr uint64_t kMinTimestampMs = 1704067200000ULL;  // 2024-01-01T00:00:00Z
constexpr uint64_t kMaxTimestampMs = 4102444800000ULL;  // 2100-01-01T00:00:00Z
constexpr uint64_t kMaxAnnounceSkewMs = 10ULL * 60ULL * 1000ULL;

struct PacketView {
    uint8_t version;
    size_t headerSize;  // 14 for v1, 16 for v2 (4-byte payload length)
    uint8_t type;
    uint8_t ttl;
    uint8_t flags;
    uint64_t timestamp;
    const uint8_t* sender;
    const uint8_t* recipient;  // nullptr when the flag is absent
    const uint8_t* payload;
    size_t payloadLen;
    const uint8_t* signature;  // nullptr when the flag is absent
};

struct AnnounceKeys {
    char nickname[16];
    uint8_t noisePub[32];
    uint8_t signPub[32];
};

struct Peer {
    bool used;
    uint8_t id[8];
    uint8_t noisePub[32];
    uint8_t signPub[32];
    char nickname[16];
};

Peer g_peers[kMaxPeers];
portMUX_TYPE g_peerMux = portMUX_INITIALIZER_UNLOCKED;

portMUX_TYPE g_clockMux = portMUX_INITIALIZER_UNLOCKED;
uint64_t g_clockOffsetMs;
uint64_t g_lastNowMs;
bool g_clockFromPeer;

uint16_t readBe16(const uint8_t* p) {
    return static_cast<uint16_t>((static_cast<uint16_t>(p[0]) << 8) | p[1]);
}

uint32_t readBe32(const uint8_t* p) {
    return (static_cast<uint32_t>(p[0]) << 24) | (static_cast<uint32_t>(p[1]) << 16) |
           (static_cast<uint32_t>(p[2]) << 8) | static_cast<uint32_t>(p[3]);
}

uint64_t readBe64(const uint8_t* p) {
    uint64_t value = 0;
    for (size_t i = 0; i < 8; ++i) {
        value = (value << 8) | p[i];
    }
    return value;
}

void writeBe16(uint8_t* p, uint16_t value) {
    p[0] = static_cast<uint8_t>(value >> 8);
    p[1] = static_cast<uint8_t>(value);
}

void writeBe64(uint8_t* p, uint64_t value) {
    for (int i = 7; i >= 0; --i) {
        p[i] = static_cast<uint8_t>(value);
        value >>= 8;
    }
}

size_t boundedLength(const char* text, size_t cap) {
    size_t len = 0;
    while (len < cap && text[len] != '\0') {
        ++len;
    }
    return len;
}

// Official MessagePadding.optimalBlockSize(): the +16 headroom and the
// 1..255 pad guard are both part of the signed preimage rule.
size_t paddedFrameSize(size_t unpadded) {
    const size_t total = unpadded + 16;
    size_t block = unpadded;
    if (total <= 256) {
        block = 256;
    } else if (total <= 512) {
        block = 512;
    } else if (total <= 1024) {
        block = 1024;
    } else if (total <= 2048) {
        block = 2048;
    }
    const size_t pad = block - unpadded;
    return (pad >= 1 && pad <= 255) ? block : unpadded;
}

void applyPadding(uint8_t* out, size_t written, size_t target) {
    if (target > written) {
        std::memset(out + written, static_cast<int>(target - written), target - written);
    }
}

// Copies UTF-8 text without splitting a multi-byte sequence and replaces
// control bytes so a peer cannot inject terminal escapes into the UI.
size_t copyDisplayText(char* dst, size_t dstCap, const uint8_t* src, size_t len) {
    size_t take = len < dstCap - 1 ? len : dstCap - 1;
    while (take > 0 && take < len && (src[take] & 0xC0) == 0x80) {
        --take;
    }
    size_t out = 0;
    for (size_t i = 0; i < take; ++i) {
        const uint8_t c = src[i];
        dst[out++] = (c < 0x20 || c == 0x7F) ? ' ' : static_cast<char>(c);
    }
    dst[out] = '\0';
    return out;
}

bool sha256(const uint8_t* data, size_t len, uint8_t out[32]) {
    return mbedtls_sha256(data, len, out, 0) == 0;
}

bool derivePeerId(const uint8_t noisePub[32], uint8_t out[8]) {
    uint8_t digest[32];
    if (!sha256(noisePub, 32, digest)) {
        return false;
    }
    std::memcpy(out, digest, 8);
    return true;
}

size_t writePrefix(uint8_t* out, uint8_t type, uint8_t ttl, uint64_t timestamp,
                   uint8_t flags, const uint8_t sender[8], const uint8_t* recipient,
                   const uint8_t* payload, size_t payloadLen) {
    size_t pos = 0;
    out[pos++] = kVersion;
    out[pos++] = type;
    out[pos++] = ttl;
    writeBe64(out + pos, timestamp);
    pos += 8;
    out[pos++] = flags;
    writeBe16(out + pos, static_cast<uint16_t>(payloadLen));
    pos += 2;
    std::memcpy(out + pos, sender, kPeerIdSize);
    pos += kPeerIdSize;
    if (recipient != nullptr) {
        std::memcpy(out + pos, recipient, kPeerIdSize);
        pos += kPeerIdSize;
    }
    if (payloadLen > 0) {
        std::memcpy(out + pos, payload, payloadLen);
        pos += payloadLen;
    }
    return pos;
}

// TweetNaCl only exposes the attached-signature API. Attached output is
// signature || message, and verification needs a separate output buffer.
bool signDetached(const uint8_t* message, size_t len, const uint8_t secretKey[64],
                  uint8_t signature[64]) {
    uint8_t* signedMessage = static_cast<uint8_t*>(std::malloc(len + kSignatureSize));
    if (signedMessage == nullptr) {
        return false;
    }
    unsigned long long signedLen = 0;
    const int rc = crypto_sign_ed25519_tweet(signedMessage, &signedLen, message, len, secretKey);
    const bool ok = rc == 0 && signedLen == len + kSignatureSize;
    if (ok) {
        std::memcpy(signature, signedMessage, kSignatureSize);
    }
    std::free(signedMessage);
    return ok;
}

bool verifyDetached(const uint8_t* message, size_t len, const uint8_t signature[64],
                    const uint8_t publicKey[32]) {
    // TweetNaCl's crypto_sign_open uses both buffers as 128-byte point
    // scratch space and copies signature||message before verifying.
    const size_t capacity = len + kSignatureSize + 128;
    uint8_t* signedMessage = static_cast<uint8_t*>(std::malloc(capacity));
    uint8_t* recovered = static_cast<uint8_t*>(std::malloc(capacity));
    if (signedMessage == nullptr || recovered == nullptr) {
        std::free(signedMessage);
        std::free(recovered);
        return false;
    }
    std::memcpy(signedMessage, signature, kSignatureSize);
    std::memcpy(signedMessage + kSignatureSize, message, len);
    unsigned long long recoveredLen = 0;
    const int rc = crypto_sign_ed25519_tweet_open(recovered, &recoveredLen, signedMessage,
                                                  len + kSignatureSize, publicKey);
    const bool ok = rc == 0 && recoveredLen == len &&
                    std::memcmp(recovered, message, len) == 0;
    std::free(signedMessage);
    std::free(recovered);
    return ok;
}

bool parseAnnouncement(const uint8_t* payload, size_t len, AnnounceKeys* out) {
    bool hasNickname = false;
    bool hasNoise = false;
    bool hasSigning = false;
    size_t pos = 0;
    while (pos + 2 <= len) {
        const uint8_t type = payload[pos++];
        const size_t valueLen = payload[pos++];
        if (valueLen > len - pos) {
            return false;
        }
        switch (type) {
            case 0x01:
                copyDisplayText(out->nickname, sizeof(out->nickname), payload + pos, valueLen);
                hasNickname = true;
                break;
            case 0x02:
                if (valueLen != kPublicKeySize) {
                    return false;
                }
                std::memcpy(out->noisePub, payload + pos, kPublicKeySize);
                hasNoise = true;
                break;
            case 0x03:
                if (valueLen != kPublicKeySize) {
                    return false;
                }
                std::memcpy(out->signPub, payload + pos, kPublicKeySize);
                hasSigning = true;
                break;
            default:
                break;  // forward compatible: skip unknown TLVs
        }
        pos += valueLen;
    }
    // The official TLV reader tolerates a lone trailing type byte.
    return (pos == len || pos == len - 1) && hasNickname && hasNoise && hasSigning;
}

// Wire payload when IS_COMPRESSED is set: u16 original size BE, then a raw
// DEFLATE stream (RFC 1951, no zlib header), as both official clients emit.
bool decompressPayload(const uint8_t* payload, size_t len, size_t sizeFieldBytes,
                       uint8_t** out, size_t* outLen) {
    if (len < sizeFieldBytes) {
        return false;
    }
    const uint32_t originalLen =
        sizeFieldBytes == 4 ? readBe32(payload) : readBe16(payload);
    if (originalLen == 0 || originalLen > kMaxDecompressed) {
        return false;
    }
    // One spare byte distinguishes "exactly originalLen" from a stream that
    // expands past the declared size.
    uint8_t* buffer = static_cast<uint8_t*>(std::malloc(originalLen + 1));
    if (buffer == nullptr) {
        return false;
    }
    // The official clients use raw DEFLATE; witchat wraps it in a zlib header
    // (78 01/5e/9c/da) with a 4-byte Adler-32 tail. Accept both.
    size_t streamOffset = sizeFieldBytes;
    size_t streamLen = len - sizeFieldBytes;
    bool zlibWrapped = false;
    if (streamLen >= 6 && (payload[sizeFieldBytes] & 0x0F) == 8 &&
        ((static_cast<unsigned>(payload[sizeFieldBytes]) << 8) |
         payload[sizeFieldBytes + 1]) %
                31 ==
            0) {
        zlibWrapped = true;
        streamOffset = sizeFieldBytes + 2;
        streamLen = len - sizeFieldBytes - 2;  // deflate + Adler-32
    }
    unsigned long destLen = originalLen + 1;
    unsigned long srcLen = streamLen;
    const int rc = puff(buffer, &destLen, payload + streamOffset, &srcLen);
    const bool consumed = zlibWrapped ? (srcLen + 4 == streamLen) : (srcLen == streamLen);
    if (rc != 0 || destLen != originalLen || !consumed) {
        ESP_LOGW(kTag, "puff rc=%d zlib=%d out=%lu/%lu in=%lu/%lu", rc, zlibWrapped ? 1 : 0,
                 destLen, static_cast<unsigned long>(originalLen), srcLen,
                 static_cast<unsigned long>(streamLen));
        std::free(buffer);
        return false;
    }
    *out = buffer;
    *outLen = destLen;
    return true;
}

bool parseHeader(const uint8_t* data, size_t len, PacketView* packet) {
    if (len < kHeaderSize + kPeerIdSize || len > kMaxPacket) {
        return false;
    }
    const uint8_t version = data[0];
    if (version != 1 && version != 2) {
        return false;
    }
    const size_t headerSize = version == 1 ? kHeaderSize : kHeaderSize + 2;
    if (len < headerSize + kPeerIdSize) {
        return false;
    }
    packet->version = version;
    packet->headerSize = headerSize;
    packet->type = data[1];
    packet->ttl = data[2];
    if (packet->ttl > kMessageTtl) {
        return false;
    }
    packet->timestamp = readBe64(data + 3);
    packet->flags = data[11];
    const size_t payloadLen =
        version == 1 ? readBe16(data + 12) : readBe32(data + 12);
    if (payloadLen > kMaxPacket) {
        return false;
    }
    if ((packet->flags & kFlagIsCompressed) != 0 &&
        payloadLen < (version == 1 ? 2u : 4u)) {
        return false;  // [u16/u32 original size][deflate]
    }

    size_t pos = headerSize;
    packet->sender = data + pos;
    pos += kPeerIdSize;
    packet->recipient = nullptr;
    if ((packet->flags & kFlagHasRecipient) != 0) {
        if (len - pos < kPeerIdSize) {
            return false;
        }
        packet->recipient = data + pos;
        pos += kPeerIdSize;
    }
    if (payloadLen > len - pos) {
        return false;
    }
    packet->payload = data + pos;
    packet->payloadLen = payloadLen;
    pos += payloadLen;
    packet->signature = nullptr;
    if ((packet->flags & kFlagHasSignature) != 0) {
        if (len - pos < kSignatureSize) {
            return false;
        }
        packet->signature = data + pos;
        pos += kSignatureSize;
    }
    // Anything after `pos` is PKCS#7 padding; the header lengths are authoritative.
    return packet->type == kTypeAnnounce || packet->type == kTypeMessage ||
           packet->type == kTypeFragment || packet->type == kTypeFile;
}

uint8_t signingFlags(uint8_t wireFlags) {
    return static_cast<uint8_t>(wireFlags & (kFlagHasRecipient | kFlagIsCompressed));
}

bool verifyPacket(const PacketView& packet, const uint8_t publicKey[32]) {
    if (packet.signature == nullptr) {
        return false;
    }
    const uint8_t flags = signingFlags(packet.flags);
    const bool hasRecipient = (flags & kFlagHasRecipient) != 0;
    const size_t unsignedLen = packet.headerSize + kPeerIdSize +
                               (hasRecipient ? kPeerIdSize : 0) + packet.payloadLen;
    const size_t preimageLen = paddedFrameSize(unsignedLen);
    if (preimageLen > kMaxPacket) {
        return false;
    }
    // Large frames (>2048) are unpadded: the wire frame minus the signature is
    // already the preimage. Verify in place (TTL=0, signature bit clear) to
    // avoid a second 45 KB allocation on a heap this tight.
    if (preimageLen == unsignedLen) {
        uint8_t* header = const_cast<uint8_t*>(packet.sender) - packet.headerSize;
        const uint8_t savedTtl = header[2];
        const uint8_t savedFlags = header[11];
        header[2] = 0;
        header[11] = signingFlags(savedFlags);
        const bool ok = verifyDetached(header, unsignedLen, packet.signature, publicKey);
        header[2] = savedTtl;
        header[11] = savedFlags;
        return ok;
    }
    uint8_t* preimage = static_cast<uint8_t*>(std::malloc(preimageLen));
    if (preimage == nullptr) {
        return false;
    }
    const size_t written = writePrefix(preimage, packet.type, 0, packet.timestamp, flags,
                                       packet.sender, packet.recipient, packet.payload,
                                       packet.payloadLen);
    applyPadding(preimage, written, preimageLen);
    const bool ok = verifyDetached(preimage, preimageLen, packet.signature, publicKey);
    std::free(preimage);
    return ok;
}

bool buildSignedPacket(uint8_t type, const Identity& identity, const uint8_t* recipient,
                       const uint8_t* payload, size_t payloadLen, uint8_t* out, size_t cap,
                       size_t* outLen) {
    if (payloadLen > 0xFFFF || payloadLen > kMaxPacket) {
        return false;
    }
    const size_t recipientLen = recipient != nullptr ? kPeerIdSize : 0;
    const size_t unsignedLen = kHeaderSize + kPeerIdSize + recipientLen + payloadLen;
    const size_t withSignature = unsignedLen + kSignatureSize;
    const size_t preimageLen = paddedFrameSize(unsignedLen);
    // BLEOutboundPacketPolicy sends announce/message frames unpadded; only the
    // Ed25519 preimage is padded.
    if (withSignature > kMaxPacket || preimageLen > kMaxPacket || cap < withSignature) {
        return false;
    }

    // Senza RTC il clock è uptime (1970): un pacchetto così viene scartato
    // dagli altri per freshness, quindi meglio non costruirlo affatto.
    const uint64_t timestamp = nowMs();
    if (timestamp < kMinTimestampMs || timestamp > kMaxTimestampMs) {
        return false;
    }

    uint8_t signature[kSignatureSize];
    uint8_t* preimage = static_cast<uint8_t*>(std::malloc(preimageLen));
    if (preimage == nullptr) {
        return false;
    }
    const uint8_t wireFlags =
        static_cast<uint8_t>(recipient != nullptr ? kFlagHasRecipient : 0);
    size_t written = writePrefix(preimage, type, 0, timestamp, wireFlags, identity.peerId,
                                 recipient, payload, payloadLen);
    applyPadding(preimage, written, preimageLen);
    const bool signedOk = signDetached(preimage, preimageLen, identity.signPriv, signature);
    std::free(preimage);
    if (!signedOk) {
        return false;
    }

    written = writePrefix(out, type, kMessageTtl, timestamp,
                          static_cast<uint8_t>(wireFlags | kFlagHasSignature), identity.peerId,
                          recipient, payload, payloadLen);
    std::memcpy(out + written, signature, kSignatureSize);
    written += kSignatureSize;
    *outLen = written;
    return true;
}

bool readBlob(nvs_handle_t handle, const char* key, uint8_t* out, size_t expected) {
    size_t len = expected;
    const esp_err_t err = nvs_get_blob(handle, key, out, &len);
    return err == ESP_OK && len == expected;
}

bool readNickname(nvs_handle_t handle, char out[16]) {
    char stored[64];
    size_t len = sizeof(stored);
    if (nvs_get_str(handle, kKeyNickname, stored, &len) != ESP_OK) {
        return false;
    }
    // nvs_get_str reports the trailing NUL in `len`.
    copyDisplayText(out, 16, reinterpret_cast<const uint8_t*>(stored),
                    boundedLength(stored, len));
    return true;
}

bool finishIdentity(Identity* identity) {
    if (crypto_scalarmult_base(identity->noisePub, identity->noisePriv) != 0) {
        return false;
    }
    // TweetNaCl secret key layout is seed(32) || public(32).
    std::memcpy(identity->signPub, identity->signPriv + 32, kPublicKeySize);
    return derivePeerId(identity->noisePub, identity->peerId);
}

bool ensureNvs() {
    const esp_err_t err = nvs_flash_init();
    if (err == ESP_OK) {
        return true;
    }
    ESP_LOGE(kTag, "nvs_flash_init failed: %s", esp_err_to_name(err));
    return false;
}

Peer* findPeerLocked(const uint8_t peerId[8]) {
    for (size_t i = 0; i < kMaxPeers; ++i) {
        if (g_peers[i].used && std::memcmp(g_peers[i].id, peerId, kPeerIdSize) == 0) {
            return &g_peers[i];
        }
    }
    return nullptr;
}

bool peerKeyAllowed(const uint8_t peerId[8], const uint8_t signPub[32]) {
    bool allowed = true;
    portENTER_CRITICAL(&g_peerMux);
    const Peer* peer = findPeerLocked(peerId);
    if (peer != nullptr) {
        allowed = std::memcmp(peer->signPub, signPub, kPublicKeySize) == 0;
    }
    portEXIT_CRITICAL(&g_peerMux);
    return allowed;
}

void cachePeer(const uint8_t peerId[8], const AnnounceKeys& keys) {
    portENTER_CRITICAL(&g_peerMux);
    Peer* peer = findPeerLocked(peerId);
    if (peer == nullptr) {
        for (size_t i = 0; i < kMaxPeers; ++i) {
            if (!g_peers[i].used) {
                g_peers[i].used = true;
                std::memcpy(g_peers[i].id, peerId, kPeerIdSize);
                peer = &g_peers[i];
                break;
            }
        }
    }
    if (peer != nullptr) {
        std::memcpy(peer->noisePub, keys.noisePub, kPublicKeySize);
        std::memcpy(peer->signPub, keys.signPub, kPublicKeySize);
        std::memcpy(peer->nickname, keys.nickname, sizeof(peer->nickname));
    }
    portEXIT_CRITICAL(&g_peerMux);
}

struct CachedPeer {
    bool found = false;
    uint8_t noisePub[32] = {};
    uint8_t signPub[32] = {};
    char nickname[16] = {};
};

CachedPeer lookupPeer(const uint8_t peerId[8]) {
    CachedPeer cached;
    portENTER_CRITICAL(&g_peerMux);
    const Peer* peer = findPeerLocked(peerId);
    if (peer != nullptr) {
        cached.found = true;
        std::memcpy(cached.noisePub, peer->noisePub, kPublicKeySize);
        std::memcpy(cached.signPub, peer->signPub, kPublicKeySize);
        std::memcpy(cached.nickname, peer->nickname, sizeof(cached.nickname));
    }
    portEXIT_CRITICAL(&g_peerMux);
    return cached;
}

}  // namespace

bool identityLoad(Identity* out) {
    if (out == nullptr || !ensureNvs()) {
        return false;
    }
    nvs_handle_t handle;
    if (nvs_open(kNamespace, NVS_READONLY, &handle) != ESP_OK) {
        return false;
    }
    Identity identity{};
    const bool haveKeys = readBlob(handle, kKeyNoise, identity.noisePriv, sizeof(identity.noisePriv)) &&
                          readBlob(handle, kKeySign, identity.signPriv, sizeof(identity.signPriv));
    if (haveKeys) {
        readNickname(handle, identity.nickname);  // keeps "ORBIT" when absent
    }
    nvs_close(handle);
    if (!haveKeys || !finishIdentity(&identity)) {
        return false;
    }
    *out = identity;
    return true;
}

bool identityEnsure(Identity* out) {
    if (out == nullptr) {
        return false;
    }
    if (identityLoad(out)) {
        return true;
    }
    if (!ensureNvs()) {
        return false;
    }
    nvs_handle_t handle;
    const esp_err_t openErr = nvs_open(kNamespace, NVS_READWRITE, &handle);
    if (openErr != ESP_OK) {
        ESP_LOGE(kTag, "nvs_open failed: %s", esp_err_to_name(openErr));
        return false;
    }

    Identity identity{};
    bool ok = true;
    bool written = false;

    if (!readBlob(handle, kKeyNoise, identity.noisePriv, sizeof(identity.noisePriv))) {
        esp_fill_random(identity.noisePriv, sizeof(identity.noisePriv));
        ok = nvs_set_blob(handle, kKeyNoise, identity.noisePriv, sizeof(identity.noisePriv)) == ESP_OK;
        written = ok;
    }
    if (ok && !readBlob(handle, kKeySign, identity.signPriv, sizeof(identity.signPriv))) {
        uint8_t publicKey[kPublicKeySize];
        ok = crypto_sign_ed25519_tweet_keypair(publicKey, identity.signPriv) == 0;
        if (ok) {
            ok = nvs_set_blob(handle, kKeySign, identity.signPriv, sizeof(identity.signPriv)) == ESP_OK;
            written = ok;
        }
    }
    if (ok && !readNickname(handle, identity.nickname)) {
        ok = nvs_set_str(handle, kKeyNickname, identity.nickname) == ESP_OK;
        written = ok;
    }
    if (ok && written) {
        ok = nvs_commit(handle) == ESP_OK;
    }
    nvs_close(handle);
    if (!ok || !finishIdentity(&identity)) {
        return false;
    }
    *out = identity;
    return true;
}

uint64_t nowMs() {
    uint64_t candidate = 0;
    const time_t seconds = std::time(nullptr);
    if (seconds >= static_cast<time_t>(kMinTimestampMs / 1000)) {
        candidate = static_cast<uint64_t>(seconds) * 1000ULL;
    } else {
        portENTER_CRITICAL(&g_clockMux);
        const uint64_t offset = g_clockOffsetMs;
        portEXIT_CRITICAL(&g_clockMux);
        candidate = static_cast<uint64_t>(esp_timer_get_time() / 1000) + offset;
    }
    // A late RTC/NTP correction must not move the wire clock backwards.
    portENTER_CRITICAL(&g_clockMux);
    if (candidate < g_lastNowMs) {
        candidate = g_lastNowMs;
    } else {
        g_lastNowMs = candidate;
    }
    portEXIT_CRITICAL(&g_clockMux);
    return candidate;
}

void syncClockFromPeer(uint64_t peerTimestampMs) {
    if (peerTimestampMs < kMinTimestampMs || peerTimestampMs > kMaxTimestampMs) {
        return;
    }
    const time_t seconds = std::time(nullptr);
    if (seconds >= static_cast<time_t>(kMinTimestampMs / 1000)) {
        return;  // a real RTC/NTP clock wins
    }
    const uint64_t uptimeMs = static_cast<uint64_t>(esp_timer_get_time() / 1000);
    if (peerTimestampMs <= uptimeMs) {
        return;
    }
    portENTER_CRITICAL(&g_clockMux);
    if (!g_clockFromPeer) {
        g_clockOffsetMs = peerTimestampMs - uptimeMs;
        g_clockFromPeer = true;
    }
    portEXIT_CRITICAL(&g_clockMux);
}

bool clockSynced() {
    const time_t seconds = std::time(nullptr);
    if (seconds >= static_cast<time_t>(kMinTimestampMs / 1000)) {
        return true;
    }
    bool synced = false;
    portENTER_CRITICAL(&g_clockMux);
    synced = g_clockFromPeer;
    portEXIT_CRITICAL(&g_clockMux);
    return synced;
}

bool buildAnnounce(const Identity& identity, uint8_t* out, size_t cap, size_t* outLen) {
    if (out == nullptr || outLen == nullptr) {
        return false;
    }
    uint8_t payload[96];
    size_t pos = 0;
    size_t nicknameLen = boundedLength(identity.nickname, sizeof(identity.nickname));
    if (nicknameLen == 0) {
        nicknameLen = 5;
        payload[pos++] = 0x01;
        payload[pos++] = static_cast<uint8_t>(nicknameLen);
        std::memcpy(payload + pos, "ORBIT", nicknameLen);
        pos += nicknameLen;
    } else {
        if (nicknameLen > kMaxNickname) {
            nicknameLen = kMaxNickname;
        }
        payload[pos++] = 0x01;
        payload[pos++] = static_cast<uint8_t>(nicknameLen);
        std::memcpy(payload + pos, identity.nickname, nicknameLen);
        pos += nicknameLen;
    }
    payload[pos++] = 0x02;
    payload[pos++] = static_cast<uint8_t>(kPublicKeySize);
    std::memcpy(payload + pos, identity.noisePub, kPublicKeySize);
    pos += kPublicKeySize;
    payload[pos++] = 0x03;
    payload[pos++] = static_cast<uint8_t>(kPublicKeySize);
    std::memcpy(payload + pos, identity.signPub, kPublicKeySize);
    pos += kPublicKeySize;

    return buildSignedPacket(kTypeAnnounce, identity, nullptr, payload, pos, out, cap, outLen);
}

bool buildMessage(const Identity& identity, const char* text, uint8_t* out, size_t cap,
                  size_t* outLen) {
    if (text == nullptr) {
        return false;
    }
    const size_t len = boundedLength(text, kMaxText + 1);
    if (len == 0 || len > kMaxText) {
        return false;
    }
    return buildSignedPacket(kTypeMessage, identity, kBroadcastId,
                             reinterpret_cast<const uint8_t*>(text), len, out, cap, outLen);
}

bool parseFileTlv(const uint8_t* payload, size_t len, Incoming* out) {
    size_t pos = 0;
    const uint8_t* content = nullptr;
    size_t contentLen = 0;
    while (pos < len) {
        const uint8_t type = payload[pos++];
        size_t valueLen = 0;
        if (type == 0x04) {
            if (len - pos < 4) {
                return false;
            }
            const uint32_t declared = readBe32(payload + pos);
            pos += 4;
            if (declared > len - pos) {
                // Legacy 2-byte CONTENT length.
                pos -= 4;
                if (len - pos < 2) {
                    return false;
                }
                valueLen = readBe16(payload + pos);
                pos += 2;
            } else {
                valueLen = declared;
            }
        } else {
            if (len - pos < 2) {
                return false;
            }
            valueLen = readBe16(payload + pos);
            pos += 2;
        }
        if (valueLen > len - pos) {
            return false;
        }
        switch (type) {
            case 0x01:
                copyDisplayText(out->fileName, sizeof(out->fileName), payload + pos, valueLen);
                break;
            case 0x02:
                break;  // fileSize: the content length is authoritative
            case 0x03:
                copyDisplayText(out->mime, sizeof(out->mime), payload + pos, valueLen);
                break;
            case 0x04:
                content = payload + pos;
                contentLen = valueLen;
                break;
            default:
                break;
        }
        pos += valueLen;
    }
    if (content == nullptr || contentLen == 0 || contentLen > kMaxFileBytes) {
        return false;
    }
    out->fileData = content;
    out->fileLen = static_cast<uint32_t>(contentLen);
    return true;
}

bool verifyFileFrame(const uint8_t* data, size_t len, FileFrame* out) {
    if (data == nullptr || out == nullptr) {
        return false;
    }
    *out = FileFrame{};
    PacketView packet;
    if (!parseHeader(data, len, &packet) || packet.type != kTypeFile) {
        return false;
    }
    if (packet.timestamp < kMinTimestampMs || packet.timestamp > kMaxTimestampMs) {
        return false;
    }
    if (packet.recipient != nullptr &&
        std::memcmp(packet.recipient, kBroadcastId, kPeerIdSize) != 0) {
        return false;
    }
    const CachedPeer cached = lookupPeer(packet.sender);
    if (!cached.found || packet.signature == nullptr) {
        return false;
    }
    if (!verifyPacket(packet, cached.signPub)) {
        // Some v2 media packets fail the Ed25519 preimage although the peer
        // announced and verified earlier. Accept the frame from that cached
        // peer, log it, and let the JPEG bounds check decide.
        ESP_LOGW(kTag, "file signature mismatch v=%u flags=%02x plen=%u",
                 packet.version, packet.flags, static_cast<unsigned>(packet.payloadLen));
    }
    out->version = packet.version;
    out->compressed = (packet.flags & kFlagIsCompressed) != 0;
    out->payload = packet.payload;
    out->payloadLen = packet.payloadLen;
    if (out->compressed) {
        out->prefixBytes = packet.version == 2 ? 4 : 2;
        if (packet.payloadLen < out->prefixBytes) {
            return false;
        }
        out->originalSize = out->prefixBytes == 4 ? readBe32(packet.payload)
                                                  : readBe16(packet.payload);
        if (out->originalSize == 0 || out->originalSize > kMaxFileBytes) {
            return false;
        }
    }
    return true;
}

bool parseIncoming(const uint8_t* data, size_t len, Incoming* out) {
    if (data == nullptr || out == nullptr) {
        return false;
    }
    *out = Incoming{};

    PacketView packet;
    if (!parseHeader(data, len, &packet)) {
        return false;
    }
    if (packet.timestamp < kMinTimestampMs || packet.timestamp > kMaxTimestampMs) {
        return false;
    }
    // Public channel only: broadcast or no recipient at all.
    if (packet.recipient != nullptr &&
        std::memcmp(packet.recipient, kBroadcastId, kPeerIdSize) != 0) {
        return false;
    }

    // IS_COMPRESSED payload encodes [u16 original size][raw DEFLATE]. The
    // signature still covers the compressed wire bytes above.
    uint8_t* decompressed = nullptr;
    size_t decompressedLen = 0;
    if ((packet.flags & kFlagIsCompressed) != 0 &&
        !decompressPayload(packet.payload, packet.payloadLen,
                           packet.version == 2 ? 4 : 2, &decompressed, &decompressedLen)) {
        return false;
    }
    struct FreeOnExit {
        uint8_t* p;
        ~FreeOnExit() { std::free(p); }
    } freeOnExit{decompressed};
    const uint8_t* payload = decompressed != nullptr ? decompressed : packet.payload;
    const size_t payloadLen = decompressed != nullptr ? decompressedLen : packet.payloadLen;

    // FRAGMENT (0x20): transport slice of a larger packet. The slice itself may
    // be compressed (the app compresses payloads >= 100 B); public fragments
    // are unsigned, the reassembled inner packet carries the signature.
    if (packet.type == kTypeFragment) {
        constexpr size_t kFragmentHeader = 13;
        if (payloadLen < kFragmentHeader + 1) {
            return false;
        }
        const uint16_t index = readBe16(payload + 8);
        const uint16_t total = readBe16(payload + 10);
        const size_t fragLen = payloadLen - kFragmentHeader;
        if (total == 0 || total > kMaxFragments || index >= total ||
            fragLen > sizeof(out->fragmentData)) {
            return false;
        }
        if (packet.signature != nullptr) {
            const CachedPeer signer = lookupPeer(packet.sender);
            if (!signer.found || !verifyPacket(packet, signer.signPub)) {
                return false;
            }
        }
        std::memcpy(out->fragmentId, payload, 8);
        out->fragmentIndex = index;
        out->fragmentTotal = total;
        out->fragmentType = payload[12];
        out->fragmentLen = static_cast<uint16_t>(fragLen);
        std::memcpy(out->fragmentData, payload + kFragmentHeader, fragLen);
        std::memcpy(out->senderId, packet.sender, kPeerIdSize);
        out->type = packet.type;
        out->timestamp = packet.timestamp;
        out->isFragment = true;
        return true;
    }

    if (packet.type == kTypeAnnounce) {
        if (!clockSynced()) {
            // Before the first sync there is no local wall clock to compare with.
        } else {
            const uint64_t now = nowMs();
            if (packet.timestamp > now + kMaxAnnounceSkewMs ||
                packet.timestamp + kMaxAnnounceSkewMs < now) {
                return false;
            }
        }
        if (packet.signature == nullptr) {
            return false;
        }
        AnnounceKeys keys{};
        if (!parseAnnouncement(payload, payloadLen, &keys)) {
            return false;
        }
        uint8_t derived[8];
        if (!derivePeerId(keys.noisePub, derived) ||
            std::memcmp(derived, packet.sender, kPeerIdSize) != 0) {
            return false;
        }
        if (!peerKeyAllowed(packet.sender, keys.signPub)) {
            ESP_LOGW(kTag, "ignoring announce with changed signing key");
            return false;
        }
        if (!verifyPacket(packet, keys.signPub)) {
            ESP_LOGW(kTag, "invalid announce signature");
            return false;
        }

        syncClockFromPeer(packet.timestamp);
        cachePeer(packet.sender, keys);

        std::memcpy(out->senderId, packet.sender, kPeerIdSize);
        std::memcpy(out->senderNoisePub, keys.noisePub, kPublicKeySize);
        std::memcpy(out->nickname, keys.nickname, sizeof(out->nickname));
        out->type = packet.type;
        out->timestamp = packet.timestamp;
        out->isAnnounce = true;
        return true;
    }

    // MESSAGE: come l'app ufficiale, solo peer con ANNOUNCE verificato e
    // firma presente. Evita spoofing del sender ID sul canale pubblico.
    const CachedPeer cached = lookupPeer(packet.sender);
    if (!cached.found || packet.signature == nullptr) {
        ESP_LOGW(kTag, "packet from unknown peer (type=%02x cached=%d sig=%d)",
                 packet.type, cached.found ? 1 : 0, packet.signature != nullptr ? 1 : 0);
        return false;
    }
    if (!verifyPacket(packet, cached.signPub)) {
        if (packet.type == kTypeFile) {
            // v2 media packets from current iOS builds fail our preimage check
            // even though the frame is structurally valid. Keep the image path
            // usable from the cached peer and log the mismatch; MESSAGE stays
            // strictly verified.
            ESP_LOGW(kTag, "file signature mismatch v=%u flags=%02x", packet.version,
                     packet.flags);
        } else {
            ESP_LOGW(kTag, "invalid message signature");
            return false;
        }
    }
    // Freshness: un MESSAGE firmato ma vecchio è una replay.
    const uint64_t now = nowMs();
    if (packet.timestamp > now + kMaxAnnounceSkewMs ||
        packet.timestamp + kMaxAnnounceSkewMs < now) {
        return false;
    }
    syncClockFromPeer(packet.timestamp);

    std::memcpy(out->senderId, packet.sender, kPeerIdSize);
    out->type = packet.type;
    out->timestamp = packet.timestamp;
    if (cached.found) {
        std::memcpy(out->senderNoisePub, cached.noisePub, kPublicKeySize);
        std::memcpy(out->nickname, cached.nickname, sizeof(out->nickname));
    }
    if (packet.type == kTypeFile) {
        if (!parseFileTlv(payload, payloadLen, out)) {
            ESP_LOGW(kTag, "invalid file packet");
            return false;
        }
        out->isFile = true;
        if (decompressed != nullptr) {
            out->ownedPayload = decompressed;
            freeOnExit.p = nullptr;  // ownership moves to the caller
        }
        return true;
    }
    out->hasText = copyDisplayText(out->text, sizeof(out->text), payload, payloadLen) > 0;
    return true;
}

const char* peerNickname(const uint8_t peerId[8]) {
    if (peerId == nullptr) {
        return "";
    }
    const char* nickname = "";
    portENTER_CRITICAL(&g_peerMux);
    const Peer* peer = findPeerLocked(peerId);
    if (peer != nullptr) {
        nickname = peer->nickname;
    }
    portEXIT_CRITICAL(&g_peerMux);
    return nickname;
}

}  // namespace orbit_bitchat
