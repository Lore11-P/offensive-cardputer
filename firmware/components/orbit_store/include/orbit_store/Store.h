#pragma once

#include <cstdint>
#include <string>
#include <vector>


namespace orbit_store {

struct GameInfo {
    std::string id;
    std::string name;
    std::string version;
    std::string desc;
    std::string url;
    std::string sha256;
    uint32_t size = 0;
};

constexpr const char* kGamesDir = "/littlefs/games";





bool mountSd(uint8_t maxFiles = 6);

bool sdMounted();



bool unmountSd();
bool mountLittleFs();



bool wifiEnsureDriver();
void wifiShutdownDriver();
bool ensureWifi(std::string* error);
bool currentSsid(std::string& ssid);
bool saveWifi(const std::string& ssid, const std::string& password);

bool fetchCatalog(std::vector<GameInfo>& out, std::string* error);
bool downloadGame(const GameInfo& game, std::string* error);
bool gameInstalled(const GameInfo& game);
std::vector<std::string> installedGames();
std::string gamePath(const std::string& id);

}  
