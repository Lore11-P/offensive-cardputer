#pragma once

#include <cstdint>

namespace games {
namespace scores {




uint32_t best(const char* game);

bool submit(const char* game, uint32_t score);

bool preferSD();

void mergeBackends();

}  
}  
