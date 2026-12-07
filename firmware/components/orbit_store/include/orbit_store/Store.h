#pragma once

#include <cstdint>
#include <string>
#include <vector>

// Store di OrbitOS 3.0: catalogo firmato ECDSA P-256 + giochi .wren sulla SD.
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

// maxFiles is the number of simultaneously open files and only affects the SD
// RAM footprint: the VFS context is one block of 8,832 + maxFiles * 4,136 B
// (33,648 B at 6, 12,968 B at 1). A caller that needs more slots upgrades the
// live mount; a mount that cannot allocate its context retries with one slot.
bool mountSd(uint8_t maxFiles = 6);
// True while a FATFS volume is mounted on /sd.
bool sdMounted();
// Unmounts /sd and releases SPI2 (~16-37 KB back to the heap). Call it only
// between screens: any FILE* opened on /sd becomes invalid. Returns false when
// nothing was mounted.
bool unmountSd();
bool mountLittleFs();
// Driver WiFi condiviso: lo Store lo usa per i download, i moduli di analisi
// per scan/attacchi. wifiEnsureDriver() non connette; wifiShutdownDriver()
// ferma e deinizializza il driver (usare prima di un modulo che cambia modo).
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

}  // namespace orbit_store
