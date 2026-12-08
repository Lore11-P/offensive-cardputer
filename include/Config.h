#pragma once

#include <Arduino.h>
#include <string>

#include "ModuleFlags.h"




namespace config {



enum class Module : uint8_t {
    Ble = 0,
    Wifi,
    Ir,
    Games,
    Settings,
    Sd,
    Radar,
    Radio,
    Chat,
    Music,
    BadUsb,
    PcapTools,
    BleExt,
    Count
};


constexpr size_t kChatNicknameMax = 6;

struct Settings {
    uint8_t brightness = 128;      
    uint8_t rotation = 1;          
    uint8_t theme = 0;             
    uint16_t modules = 0xFFFF;     
    uint16_t bleDurationSec = 30;  
    uint16_t bleIntervalMs = 100;  
    uint8_t irRepeat = 2;          
    uint16_t irTvbgDelayMs = 120;  
    uint16_t sleepTimeoutSec = 120;  

    
    
    uint8_t radarSensitivity = 3;

    
    std::string chatNickname;

    
    std::string chatRecipient;

    
    
    bool chatNotify = true;
};

void begin();
const Settings& get();

bool save();
void reset();

uint8_t brightness();
void setBrightness(uint8_t value);

uint8_t rotation();
void setRotation(uint8_t index);


uint8_t theme();
void setTheme(uint8_t index);

bool moduleEnabled(Module module);
bool moduleCompiled(Module module);
void setModuleEnabled(Module module, bool enabled);

uint16_t bleDurationSec();
void setBleDurationSec(uint16_t seconds);
uint16_t bleIntervalMs();
void setBleIntervalMs(uint16_t ms);
uint8_t irRepeat();
void setIrRepeat(uint8_t repeats);
uint16_t irTvbgDelayMs();
void setIrTvbgDelayMs(uint16_t ms);
uint16_t sleepTimeoutSec();
void setSleepTimeoutSec(uint16_t seconds);


uint8_t radarSensitivity();
void setRadarSensitivity(uint8_t level);


const std::string& chatNickname();
void setChatNickname(const std::string& nickname);


const std::string& chatRecipient();
void setChatRecipient(const std::string& recipient);


bool chatNotifyEnabled();
void setChatNotifyEnabled(bool enabled);


std::string toJson();
bool applyJson(const char* json, size_t len);
bool exportToFile(const char* path = "/config.json");
bool importFromFile(const char* path = "/config.json");

}  
