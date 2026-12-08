#pragma once

#include <string>

#include "ModuleFlags.h"

#if ENABLE_MODULE_BADUSB

namespace badusb {


bool runScript(const std::string& path, const std::string& name, bool preferSd);

}  

#endif  
