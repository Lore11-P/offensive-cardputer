#pragma once

#include <cstdint>



namespace mascot {

struct View {
    uint32_t score = 0;
    uint8_t affection = 0;  
    uint8_t hearts = 0;     
    bool blink = false;
    bool happy = false;
    const char* speech = "";
    const char* event = "";
    uint32_t nowMs = 0;
};



void drawScene(const View& view);

}  
