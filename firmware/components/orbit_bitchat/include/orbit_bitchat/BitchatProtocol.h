#pragma once

#include <cstddef>
#include <cstdint>










namespace orbit_bitchat {

constexpr size_t kMaxPacket = 96 * 1024;  


constexpr size_t kMaxText = 80;


constexpr size_t kMaxFileBytes = 96 * 1024;
constexpr size_t kMaxFragments = 1024;
constexpr uint8_t kTypeAnnounce = 0x01;
constexpr uint8_t kTypeMessage = 0x02;
constexpr uint8_t kTypeFragment = 0x20;
constexpr uint8_t kTypeFile = 0x22;
constexpr uint8_t kBroadcastId[8] = {0xFF, 0xFF, 0xFF, 0xFF,
                                     0xFF, 0xFF, 0xFF, 0xFF};

struct Identity {
    uint8_t peerId[8] = {};       
    uint8_t noisePriv[32] = {};   
    uint8_t noisePub[32] = {};    
    uint8_t signPriv[64] = {};    
    uint8_t signPub[32] = {};     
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

    
    
    bool isFragment = false;
    uint8_t fragmentId[8] = {};
    uint16_t fragmentIndex = 0;
    uint16_t fragmentTotal = 0;
    uint8_t fragmentType = 0;
    uint16_t fragmentLen = 0;
    uint8_t fragmentData[512] = {};

    
    
    bool isFile = false;
    const uint8_t* fileData = nullptr;
    uint32_t fileLen = 0;
    
    
    uint8_t* ownedPayload = nullptr;
    char mime[32] = {};
    char fileName[40] = {};
};


bool identityLoad(Identity* out);
bool identityEnsure(Identity* out);




uint64_t nowMs();
void syncClockFromPeer(uint64_t peerTimestampMs);
bool clockSynced();


bool buildAnnounce(const Identity& identity, uint8_t* out, size_t cap, size_t* outLen);
bool buildMessage(const Identity& identity, const char* text, uint8_t* out, size_t cap,
                  size_t* outLen);



bool parseIncoming(const uint8_t* data, size_t len, Incoming* out);




struct FileFrame {
    uint8_t version = 0;
    bool compressed = false;
    size_t prefixBytes = 0;
    uint32_t originalSize = 0;
    const uint8_t* payload = nullptr;
    size_t payloadLen = 0;
};
bool verifyFileFrame(const uint8_t* data, size_t len, FileFrame* out);



bool parseFileTlv(const uint8_t* data, size_t len, Incoming* out);


const char* peerNickname(const uint8_t peerId[8]);

}  
