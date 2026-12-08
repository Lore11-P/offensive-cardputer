#pragma once

#include <string>
#include <vector>











namespace wifisetup {

struct Network {
    std::string ssid;
    std::string bssid;
    int rssi = 0;
    int channel = 1;
    int auth = 0;
};


const char* securityName(int auth);


bool loadCredentials(std::string& ssid, std::string& password);
bool saveCredentials(const std::string& ssid, const std::string& password);
void forgetCredentials();
bool hasCredentials();



bool scanNetworks(std::vector<Network>& networks, const std::string& parent);


int chooseNetwork(const std::vector<Network>& networks, const std::string& parent);


bool scanAndConnect(const std::string& parent);


bool connect(const std::string& ssid, const std::string& password,
             const std::string& parent);



bool ensureConnected(bool interactive, const std::string& parent);

void disconnect();


void runSettings(const std::string& parent);

}  
