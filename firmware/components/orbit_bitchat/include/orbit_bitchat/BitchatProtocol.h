#pragma once

#include <cstddef>
#include <cstdint>

// BitChat wire protocol (official permissionlesstech/bitchat):
// - GATT service F47B5E2D-4A9E-4C5A-9B3F-8E1D2C3A4B5C
// - characteristic A1B2C3D4-E5F6-4A5B-8C9D-0E1F2A3B4C5D
// - v1 packet: 14-byte header, 8-byte sender, optional 8-byte recipient,
//   payload, optional Ed25519 signature. The signing preimage is PKCS#7
//   padded to 256/512/1024/2048; ANNOUNCE/MESSAGE BLE frames are unpadded
//   (BLEOutboundPacketPolicy only pads Noise packets).
// This module is public-channel only (#bluetooth): announce + plaintext
// broadcast messages. Private Noise sessions are intentionally not included.
namespace orbit_bitchat {

constexpr size_t kMaxPacket = 96 * 1024;  // file packets are ~45 KB
// 80 bytes keeps MESSAGE at 174 B: under the ~185 B iPhone BLE MTU, so a
// message stays a single frame without entering the fragment path.
constexpr size_t kMaxText = 80;
// Public image transfer: the official app downsamples to 448 px / ~45 KB.
// Larger payloads are dropped instead of exhausting the heap.
constexpr size_t kMaxFileBytes = 96 * 1024;
constexpr size_t kMaxFragments = 1024;
constexpr uint8_t kTypeAnnounce = 0x01;
constexpr uint8_t kTypeMessage = 0x02;
constexpr uint8_t kTypeFragment = 0x20;
constexpr uint8_t kTypeFile = 0x22;
constexpr uint8_t kBroadcastId[8] = {0xFF, 0xFF, 0xFF, 0xFF,
                                     0xFF, 0xFF, 0xFF, 0xFF};

struct Identity {
    uint8_t peerId[8] = {};       // first 8 bytes of SHA256(noisePublic)
    uint8_t noisePriv[32] = {};   // X25519 private
    uint8_t noisePub[32] = {};    // X25519 public
    uint8_t signPriv[64] = {};    // Ed25519 secret key (TweetNaCl format)
    uint8_t signPub[32] = {};     // Ed25519 public
    char nickname[16] = "ORBIT";
};

struct Incoming {
    uint8_t type = 0;
    uint8_t senderId[8] = {};
    uint8_t senderNoisePub[32] = {};
    char nickname[16] = {};
    char text[kMaxText + 1] = {};
    bool isAnnounce = false;
    bool hasText = false;
    uint64_t timestamp = 0;

    // FRAGMENT (0x20): one slice of a larger packet. Public fragments are
    // unsigned; the reassembled inner packet is signed and verified.
    bool isFragment = false;
    uint8_t fragmentId[8] = {};
    uint16_t fragmentIndex = 0;
    uint16_t fragmentTotal = 0;
    uint8_t fragmentType = 0;
    uint16_t fragmentLen = 0;
    uint8_t fragmentData[512] = {};

    // FILE (0x22): broadcast attachment. `fileData` points into the buffer
    // passed to parseIncoming and stays valid until that buffer is reused.
    bool isFile = false;
    const uint8_t* fileData = nullptr;
    uint32_t fileLen = 0;
    // When the file payload was compressed, `fileData` points into this
    // heap buffer; the caller must std::free() it after use.
    uint8_t* ownedPayload = nullptr;
    char mime[32] = {};
    char fileName[40] = {};
};

// Loads or creates the identity in NVS namespace "orbit-bitchat".
bool identityLoad(Identity* out);
bool identityEnsure(Identity* out);

// Wall clock used on the wire. If the device has no RTC/NTP, the first
// verified ANNOUNCE (or signed MESSAGE from a cached peer) supplies a
// timestamp and this offset is used. nowMs() is monotonic.
uint64_t nowMs();
void syncClockFromPeer(uint64_t peerTimestampMs);
bool clockSynced();

// Builds a signed ANNOUNCE (type 0x01) or MESSAGE (type 0x02) packet.
bool buildAnnounce(const Identity& identity, uint8_t* out, size_t cap, size_t* outLen);
bool buildMessage(const Identity& identity, const char* text, uint8_t* out, size_t cap,
                  size_t* outLen);

// Parses and authenticates an incoming packet. ANNOUNCE is signature-checked
// and cached by peer ID; MESSAGE from a known peer is returned as hasText.
bool parseIncoming(const uint8_t* data, size_t len, Incoming* out);

// A complete FILE (0x22) frame, signature-verified but not decompressed.
// `payload` points into the caller's buffer; `prefixBytes` is the width of the
// original-size prefix (2 for v1, 4 for v2) when `compressed`.
struct FileFrame {
    uint8_t version = 0;
    bool compressed = false;
    size_t prefixBytes = 0;
    uint32_t originalSize = 0;
    const uint8_t* payload = nullptr;
    size_t payloadLen = 0;
};
bool verifyFileFrame(const uint8_t* data, size_t len, FileFrame* out);

// Parses a decompressed file TLV (mime/name/content). `fileData` points into
// `data`; the caller keeps the buffer alive while using it.
bool parseFileTlv(const uint8_t* data, size_t len, Incoming* out);

// Returns the cached nickname for a peer ID, or "".
const char* peerNickname(const uint8_t peerId[8]);

}  // namespace orbit_bitchat
