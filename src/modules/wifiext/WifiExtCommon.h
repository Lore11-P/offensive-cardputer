#pragma once

#include <cstdint>
#include <string>


namespace wifiext {

std::string shorten(const std::string& text, size_t maxLen);
std::string trim(const std::string& text);
std::string hexBytes(const uint8_t* data, size_t len);


std::string sdFreeText();


bool ensureDir();


bool appendSd(const char* path, const std::string& text);

}  
