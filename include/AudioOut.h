#pragma once

#include <Audio.h>
#include <stdint.h>







namespace audioout {




Audio& decoder();



bool decoderReady();



bool decoderRunning();


int volume();
void setVolume(int value);





bool beginPlayback();




bool beginPlaybackLegacy();



void endPlaybackLegacy();



void reinit();



void endPlayback();




void releaseDecoder();



void pump();




const char* streamStation();
const char* streamTitle();
void clearMetadata();





bool startRecording(const char* path);
uint32_t stopRecording();  
bool recording();
uint32_t recordingBytes();       
uint32_t recordingSampleRate();
uint32_t recordingDropped();     
bool recordingError();           

}  
