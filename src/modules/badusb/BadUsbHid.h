#pragma once

#include <cstdint>

#include "ModuleFlags.h"

#if ENABLE_MODULE_BADUSB


namespace badusb {
namespace hid {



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
    kF12,
    kLeftCtrl,
    kLeftShift,
    kLeftAlt,
    kLeftGui
};


bool begin();


bool connected();


void releaseAll();


bool press(uint8_t code);
bool release(uint8_t code);


bool tap(uint8_t code, uint32_t holdMs);

}  
}  

#endif  
