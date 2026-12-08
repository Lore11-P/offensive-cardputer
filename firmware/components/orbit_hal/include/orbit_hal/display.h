#pragma once

#include <cstdint>

#include <lgfx/v1/LGFXBase.hpp>

namespace orbit_hal {


bool displayBegin();
lgfx::LGFXBase& display();

lgfx::LGFX_Device& displayDevice();
void displayBrightness(uint8_t value);
void displayClear(uint16_t color);
void displayText(int x, int y, const char* text, uint16_t fg, uint16_t bg);
void displayPresent();

}  
