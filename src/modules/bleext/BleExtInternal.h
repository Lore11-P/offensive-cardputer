#pragma once

#include <Arduino.h>
#include <NimBLEDevice.h>

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "ModuleFlags.h"
#include "Navigation.h"






namespace bleext {



constexpr int kMaxDevices = 64;


constexpr int kRssiFloor = -95;
constexpr int kRssiCeil = -35;

struct AdvertRecord {
  char address[18] = {0};
  uint8_t native[6] = {0};
  char name[32] = {0};
  uint8_t addressType = 0;
  uint8_t advType = 0;
  uint16_t companyId = 0xFFFF;
  int8_t rssi = -127;
  int8_t bestRssi = -127;
  uint8_t manufacturerLen = 0;
  
  
  uint8_t manufacturer[4] = {0};
  uint8_t payloadLen = 0;  
  uint8_t payload[31] = {0};
  uint8_t serviceUuidCount = 0;
  uint8_t tags = 0;
  bool hasName = false;
  bool hasManufacturer = false;
  bool connectable = false;
  bool hasSppUuid = false;
  uint32_t firstSeenMs = 0;
  uint32_t lastSeenMs = 0;
  uint32_t bestSeenMs = 0;
  uint32_t hits = 0;
};


static_assert(sizeof(AdvertRecord) <= 124, "AdvertRecord oltre il budget RAM");

struct DeviceSummary {
  char address[18] = {0};
  char name[32] = {0};
  uint8_t addressType = 0;
  uint8_t advType = 0;
  uint8_t serviceUuidCount = 0;
  uint8_t tags = 0;
  int8_t rssi = -127;
  int8_t bestRssi = -127;
  bool hasName = false;
  bool hasManufacturer = false;
  bool connectable = false;
  uint32_t firstSeenMs = 0;
  uint32_t lastSeenMs = 0;
  uint32_t bestSeenMs = 0;
  uint32_t hits = 0;
};



extern DeviceSummary g_deviceRows[kMaxDevices];



using AdvertHandler = void (*)(const AdvertRecord&);

void ensureBle();
NimBLEScan* scanOrNull();

void setScanHandler(AdvertHandler handler);
void clearScanHandler();
NimBLEAdvertisedDeviceCallbacks* scanCallbacks();

void resetDevices();

bool ingestDevice(const AdvertRecord& record);
int deviceCount();

int snapshotSummaries(DeviceSummary* out, int maxOut, bool strongestFirst);

void configureScan(NimBLEScan* scan, bool active);

void stopScan(NimBLEScan* scan);



navigation::EventData runScanWindow(NimBLEScan* scan, uint32_t durationMs,
                                    const std::function<void()>& draw = nullptr,
                                    uint32_t drawEveryMs = 40);

std::string shortenText(const std::string& text, size_t maxLen);
std::string formatAge(uint32_t ageMs);
void formatAddress(const uint8_t* native, char out[18]);
bool containsNoCase(const char* haystack, const char* needle);



uint8_t advEventToPdu(uint8_t eventType);

uint16_t rssiColor(int rssi);
float rssiFraction(int rssi);
int rssiToMeters(int rssi);
int beepIntervalMs(int level, int rssi);
void drawSegmentBar(int x, int y, int w, int h, int segments, float fraction,
                    float peak, uint16_t color);

int chooseList(const std::string& title, const std::string& parent,
               const std::vector<std::string>& labels, const std::string& hint);

void runAirTagFinder();
#if ENABLE_OFFENSIVE
void runAirTagSpoof();
#endif
void runFlipperFinder();
void runGattEnum();
void runSkimmerDetect();
void runWardrivingMenu();
void runBleCapture();

}  
