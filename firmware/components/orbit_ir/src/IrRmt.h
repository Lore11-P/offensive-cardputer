#pragma once

#include <cstdint>
#include <vector>

#include "IrProtocol.h"

namespace orbit_ir {


constexpr int kExtraRepeats = 2;



bool sendCommand(const IrCommand& command);


bool sendDurations(const std::vector<int32_t>& durations, int repeats);


void releaseTx();

}  
