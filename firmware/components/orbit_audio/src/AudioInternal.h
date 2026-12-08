#pragma once



#include <cstddef>
#include <cstdint>

namespace orbit_audio {
namespace internal {



bool setOutputRate(uint32_t rate);



bool writeStereo(const int16_t* samples, size_t count, volatile bool* stopFlag);

void setPositionMs(uint32_t ms);
void setDurationMs(uint32_t ms);
void markPlaying();
void setError(const char* text);



void resetPlayback();
void finishPlayback();

bool stopRequested(volatile bool* stopFlag);

}  
}  
