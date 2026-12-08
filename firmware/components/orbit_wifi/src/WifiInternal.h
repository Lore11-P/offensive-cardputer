#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include <esp_wifi.h>


namespace orbit_wifi {

constexpr uint8_t kMaxNetworks = 24;
constexpr uint8_t kChannelCount = 13;

struct Network {
    std::string ssid;  
    uint8_t bssid[6] = {};
    int8_t rssi = 0;
    uint8_t channel = 1;
    wifi_auth_mode_t auth = WIFI_AUTH_OPEN;
};

inline uint8_t clampChannel(int channel) {
    if (channel < 1) {
        return 1;
    }
    if (channel > kChannelCount) {
        return kChannelCount;
    }
    return static_cast<uint8_t>(channel);
}



bool radioBeginSta();
void radioStop();

void configureCountry();


bool scanNetworks(std::vector<Network>& out);

std::string bssidText(const uint8_t bssid[6]);
std::string networkLabel(const Network& network);
std::string shortText(const std::string& text, size_t maxLen);


void attackDeauth(const Network& target);
void attackEvilTwinPortal(const Network& target);

void runDeauthTarget();
void runDeauthFlood();
void runBeaconSpam();
void runEvilTwinPortal();

}  
