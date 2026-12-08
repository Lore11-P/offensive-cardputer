#pragma once

#include <cstdint>
#include <string>

#include "ModuleFlags.h"

#if ENABLE_MODULE_BLEHID

namespace blehid {




enum class Layout : uint8_t { It = 0, Us = 1 };


enum Special : uint8_t {
    kEnter = 0x80,
    kTab,
    kEsc,
    kBackspace,
    kDelete,
    kCapsLock,
    kInsert,
    kHome,
    kEnd,
    kPageUp,
    kPageDown,
    kUp,
    kDown,
    kLeft,
    kRight,
    kF1,
    kF2,
    kF3,
    kF4,
    kF5,
    kF6,
    kF7,
    kF8,
    kF9,
    kF10,
    kF11,
    kF12
};

namespace hid {

enum class StartError : uint8_t {
    None = 0,
    LowHeap,       
    PeerConnected, 
    Stack          
};





bool begin(const std::string& name);


void end();

StartError lastError();
bool active();



bool linkUp();
bool linkSecure();
bool authorized();
bool ready();

bool connected();
bool subscribed();
bool bootProtocol();
uint16_t peerCount();
std::string peerAddress();



struct PeerIdentity {
    uint16_t handle = 0xFFFF;
    std::string address;
};
bool peerIdentity(PeerIdentity& out);



bool authorizePeer(uint16_t expectedHandle, const std::string& expectedAddress);
void deauthorizePeer();

const std::string& deviceName();

Layout layout();
void setLayout(Layout value);

uint8_t leds();



uint32_t sentKeys();


uint32_t reportDrops();


bool mapCodepoint(uint32_t codepoint, uint8_t& usage, uint8_t& mods);



bool tapUsage(uint8_t usage, uint8_t mods = 0, uint32_t holdMs = 6);

bool tapSpecial(uint8_t code);
bool tapChar(char c);

bool tapCodepoint(uint32_t codepoint);

bool tapScriptKey(uint8_t code, uint8_t mods = 0);



size_t typeText(const std::string& text);

void releaseAll();

}  
}  

#endif  
