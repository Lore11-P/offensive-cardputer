#pragma once

#include <cstddef>
#include <cstdint>
#include <string>









namespace ota {


extern const char* const kFirmwareUrl;




const char* rootCaPem();
bool githubUrlAllowed(const std::string& url);
bool ensureClock(const std::string& parent);




bool verifyBlob(const uint8_t* data, size_t len, const uint8_t* signature,
                size_t signatureLen);



void run(const std::string& parent);

}  
