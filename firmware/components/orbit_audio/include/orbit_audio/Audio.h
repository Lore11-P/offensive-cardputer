#pragma once









#include <cstdint>
#include <string>

namespace orbit_audio {



bool begin();



void end();







bool playFile(const std::string& path, volatile bool* stopFlag);


void beep(uint16_t hz, uint16_t ms);


int volume();
void setVolume(int value);


void runMenu();


void setPaused(bool paused);
bool paused();
bool active();
uint32_t positionMs();
uint32_t durationMs();
const char* lastError();

}  
