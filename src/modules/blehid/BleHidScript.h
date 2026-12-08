#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "ModuleFlags.h"

#if ENABLE_MODULE_BLEHID

namespace blehid {



struct ScriptResult {
    bool completed = false;
    bool aborted = false;
    bool disconnected = false;
    bool flowError = false;  
    uint32_t lines = 0;
    uint32_t total = 0;
};



std::vector<std::string> listScripts(bool& preferSd);



ScriptResult runScript(const std::string& path, const std::string& name, bool preferSd);

}  

#endif  
