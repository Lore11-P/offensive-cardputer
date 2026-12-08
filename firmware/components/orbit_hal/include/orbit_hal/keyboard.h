#pragma once

#include <cstddef>
#include <cstdint>

namespace orbit_hal {

struct KeyEvent {
    bool pressed = false;
    char key = 0;       
    uint8_t row = 0;    
    uint8_t col = 0;    
};

bool keyboardBegin();

bool keyboardPoll(KeyEvent* out);

void keyboardDebug(char* out, size_t len);



bool i2cPresent(uint8_t address);
bool i2cWrite(uint8_t address, const uint8_t* data, size_t len);
bool i2cWriteReg(uint8_t address, uint8_t reg, uint8_t value);
bool i2cReadReg(uint8_t address, uint8_t reg, uint8_t* value);

}  
