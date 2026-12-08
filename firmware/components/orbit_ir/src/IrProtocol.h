#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>



namespace orbit_ir {

constexpr size_t kMaxFileBytes = 16 * 1024;
constexpr size_t kMaxCommands = 64;
constexpr size_t kMaxRawValues = 512;
constexpr size_t kMaxFavorites = 8;

enum class Protocol : uint8_t {
    Unsupported = 0,
    Nec,
    NecExt,
    Samsung32,
    Sony12,
    Sony15,
    Sony20,
    Rc5,
    Rc5x,
    Rc6,
    Lg28,
    Jvc,
    Kaseikyo,
    Rca,
    Raw,
};

struct IrCommand {
    std::string name;
    Protocol protocol = Protocol::Unsupported;
    uint32_t address = 0;
    uint32_t command = 0;
    uint32_t frequency = 38000;
    
    std::vector<int32_t> raw;
    bool truncated = false;
    bool supported = false;
};

struct ParsedFile {
    std::vector<IrCommand> commands;
    bool tooLarge = false;
    bool readError = false;
};


ParsedFile parseIrFile(const std::string& path);


std::vector<int32_t> buildDurations(const IrCommand& command);


void appendJamFrame(uint32_t data, std::vector<int32_t>& out);

bool isQuickKey(char key);
int quickKeyScore(const std::string& name, char key);

}  
