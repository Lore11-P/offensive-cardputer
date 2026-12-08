#pragma once

#include <cstdint>




namespace netguard {

constexpr const char* kPath = "/wifilab/whitelist.txt";
constexpr int kMaxEntries = 24;

struct Entry {
    uint8_t bssid[6] = {};
    bool hasBssid = false;
    char ssid[33] = {};
    bool hasSsid = false;
};


void reload();
bool ready();
int count();
const Entry& entry(int index);




bool isProtected(const uint8_t bssid[6], const char* ssid, uint8_t ssidLen);
bool isProtectedBssid(const uint8_t bssid[6]);



bool add(const uint8_t bssid[6], const char* ssid, uint8_t ssidLen);

}  
