#pragma once

#include <cstddef>
#include <cstdint>

#include "orbit_bitchat/BitchatProtocol.h"

namespace orbit_bitchat {



void imageReset();








bool imageAcceptWire(const uint8_t* data, size_t len);




bool imageDrainParked();




bool imageAcceptFragment(const Incoming& incoming);


bool imageReady();

bool imageActive();

void imageProgress(uint16_t* got, uint16_t* total);





uint8_t imageTakeLost();





bool imageSave(char* pathOut, size_t cap);



bool imageCleanupPart();





bool showJpegFile(const char* path, uint32_t autoCloseMs = 0);

}  
