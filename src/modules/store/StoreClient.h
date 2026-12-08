#pragma once

#include <string>
#include <vector>

#include "StoreLogic.h"



namespace store {

bool fetchCatalog(std::vector<GameInfo>& out, const std::string& parent);
bool downloadGame(const GameInfo& info, const std::string& parent);



bool gameInstalled(const GameInfo& info);

}  
