#pragma once

#include <cstddef>
#include <string>

namespace orbit_app {



bool textInput(const std::string& title, const std::string& parent, std::string& out,
               size_t maxLen);

}  
