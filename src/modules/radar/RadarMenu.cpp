



















#include "RadarMenu.h"

#include <Arduino.h>
#include <NimBLEDevice.h>
#include <WiFi.h>
#include <esp_wifi.h>
#include <freertos/FreeRTOS.h>

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <functional>
#include <string>
#include <vector>

#include "Config.h"
#include "Compass.h"
#include "Display.h"
#include "Logger.h"
#include "MenuManager.h"
#include "ModuleFlags.h"
#include "Navigation.h"
#include "PowerTimer.h"
#include "Ui.h"

#if ENABLE_MODULE_RADAR

namespace radar {
namespace {







constexpr int kRssiFloor = -95;
constexpr int kRssiCeil = -35;



constexpr float kRssiAtOneMeter = -59.0f;
constexpr float kPathLossExponent = 2.2f;
constexpr float kMaxRangeMeters = 30.0f;

constexpr uint8_t kWifiChannelCount = 13;
constexpr uint32_t kWifiDwellMs = 140;
constexpr uint32_t kBleBandSliceMs = 300;

constexpr int kMaxDevices = 24;
constexpr int kFinderSegments = 16;
constexpr uint32_t kFinderSliceMs = 220;
constexpr uint32_t kRadarSliceMs = 150;
constexpr uint32_t kRadarBlipTtlMs = 12000;
constexpr uint32_t kFinderLinkTimeoutMs = 6000;

constexpr uint32_t kCsiCalibrationMs = 8000;


constexpr float kBandFreqMin = 2400.0f;
constexpr float kBandFreqMax = 2484.0f;


constexpr float kBleAdvFreqMhz[3] = {2402.0f, 2426.0f, 2480.0f};





const std::string& shortenInto(std::string& scratch, const std::string& text,
                               size_t maxLen) {
    if (text.size() <= maxLen || maxLen < 2) {
        scratch = text;
    } else {
        scratch.assign(text, 0, maxLen - 1);
        scratch += '~';
    }
    return scratch;
}

const std::string& shortenInto(std::string& scratch, const char* text,
                               size_t maxLen) {
    scratch.assign(text != nullptr ? text : "");
    if (scratch.size() > maxLen && maxLen >= 2) {
        scratch.resize(maxLen - 1);
        scratch += '~';
    }
    return scratch;
}



void textFormat(int x, int y, uint16_t color, uint8_t font, const char* fmt,
                ...) {
    char buffer[96];
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(buffer, sizeof(buffer), fmt, args);
    va_end(args);
    static std::string text;
    text.assign(buffer);
    display::text(x, y, text, color, font);
}

void textCenteredFormat(int y, uint16_t color, uint8_t font, const char* fmt,
                        ...) {
    char buffer[96];
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(buffer, sizeof(buffer), fmt, args);
    va_end(args);
    static std::string text;
    text.assign(buffer);
    display::textCentered(y, text, color, font);
}



void formatAddress(char out[18], const uint8_t address[6]) {
    std::snprintf(out, 18, "%02X:%02X:%02X:%02X:%02X:%02X", address[5],
                  address[4], address[3], address[2], address[1], address[0]);
}


size_t copyDeviceName(NimBLEAdvertisedDevice* device, char* out, size_t cap) {
    out[0] = '\0';
    if (device == nullptr || cap < 2) {
        return 0;
    }
    const uint8_t* payload = device->getPayload();
    const size_t len = device->getPayloadLength();
    if (payload == nullptr) {
        return 0;
    }
    for (uint8_t wanted : {static_cast<uint8_t>(0x09), static_cast<uint8_t>(0x08)}) {
        size_t pos = 0;
        while (pos + 1 < len) {
            const uint8_t fieldLen = payload[pos];
            if (fieldLen == 0 || pos + 1 + fieldLen > len) {
                break;
            }
            if (payload[pos + 1] == wanted && fieldLen > 1) {
                size_t textLen = fieldLen - 1;
                if (textLen >= cap) {
                    textLen = cap - 1;
                }
                std::memcpy(out, payload + pos + 2, textLen);
                out[textLen] = '\0';
                return textLen;
            }
            pos += 1 + fieldLen;
        }
    }
    return 0;
}

int clampInt(int value, int low, int high) {
    return value < low ? low : (value > high ? high : value);
}


float rssiToFraction(int rssi) {
    const float span = static_cast<float>(kRssiCeil - kRssiFloor);
    return static_cast<float>(clampInt(rssi - kRssiFloor, 0, static_cast<int>(span))) / span;
}

float rssiToMeters(int rssi) {
    if (rssi <= kRssiFloor) {
        return kMaxRangeMeters * 3.0f;
    }
    const float ratio = (kRssiAtOneMeter - static_cast<float>(rssi)) / (10.0f * kPathLossExponent);
    const float meters = std::pow(10.0f, ratio);
    return std::min(meters, kMaxRangeMeters * 3.0f);
}









struct BleDevice {
    char address[18] = {0};
    char name[20] = {0};
    uint8_t bytes[6] = {0};
    int rssi = kRssiFloor;
    uint32_t lastSeenMs = 0;
    bool used = false;
};

portMUX_TYPE g_deviceMux = portMUX_INITIALIZER_UNLOCKED;
BleDevice g_devices[kMaxDevices];
int g_deviceCount = 0;


BleDevice g_deviceSnapshot[kMaxDevices];

volatile bool g_trackDevices = false;
volatile bool g_countAdverts = false;
volatile uint32_t g_advertCount = 0;


uint8_t g_targetAddr[6] = {0};
volatile bool g_hasTarget = false;
volatile int g_targetRssi = kRssiFloor;
volatile uint32_t g_targetHits = 0;
volatile uint32_t g_targetLastMs = 0;

void resetDevices() {
    portENTER_CRITICAL(&g_deviceMux);
    g_deviceCount = 0;
    for (int i = 0; i < kMaxDevices; ++i) {
        g_devices[i].used = false;
    }
    portEXIT_CRITICAL(&g_deviceMux);
}

int snapshotDevices(BleDevice* out, int maxOut) {
    portENTER_CRITICAL(&g_deviceMux);
    const int count = std::min(g_deviceCount, maxOut);
    for (int i = 0; i < count; ++i) {
        out[i] = g_devices[i];
    }
    portEXIT_CRITICAL(&g_deviceMux);
    return count;
}

void pruneDevices(uint32_t maxAgeMs) {
    const uint32_t now = millis();
    portENTER_CRITICAL(&g_deviceMux);
    int write = 0;
    for (int read = 0; read < g_deviceCount; ++read) {
        const bool alive = (now - g_devices[read].lastSeenMs) <= maxAgeMs;
        if (!alive) {
            continue;
        }
        if (write != read) {
            g_devices[write] = g_devices[read];
        }
        ++write;
    }
    g_deviceCount = write;
    portEXIT_CRITICAL(&g_deviceMux);
}

void rememberDevice(const uint8_t address[6], const char* name, int rssi) {
    
    
    char text[18];
    formatAddress(text, address);
    const uint32_t now = millis();

    portENTER_CRITICAL(&g_deviceMux);
    for (int i = 0; i < g_deviceCount; ++i) {
        if (std::strcmp(g_devices[i].address, text) == 0) {
            if (rssi > g_devices[i].rssi) {
                g_devices[i].rssi = rssi;
            }
            g_devices[i].lastSeenMs = now;
            portEXIT_CRITICAL(&g_deviceMux);
            return;
        }
    }
    if (g_deviceCount < kMaxDevices) {
        BleDevice& slot = g_devices[g_deviceCount];
        std::strncpy(slot.address, text, sizeof(slot.address) - 1);
        slot.address[sizeof(slot.address) - 1] = '\0';
        std::strncpy(slot.name, name != nullptr ? name : "(senza nome)",
                     sizeof(slot.name) - 1);
        slot.name[sizeof(slot.name) - 1] = '\0';
        std::memcpy(slot.bytes, address, 6);
        slot.rssi = rssi;
        slot.lastSeenMs = now;
        slot.used = true;
        ++g_deviceCount;
    }
    portEXIT_CRITICAL(&g_deviceMux);
}

class RadarAdvertiseCallbacks : public NimBLEAdvertisedDeviceCallbacks {
public:
    void onResult(NimBLEAdvertisedDevice* device) override {
        if (device == nullptr) {
            return;
        }
        if (g_countAdverts) {
            ++g_advertCount;
        }

        const uint8_t* native = device->getAddress().getNative();
        const int rssi = device->getRSSI();

        if (g_hasTarget && std::memcmp(native, g_targetAddr, 6) == 0) {
            if (rssi > g_targetRssi) {
                g_targetRssi = rssi;
            }
            g_targetLastMs = millis();
            ++g_targetHits;
        }

        if (g_trackDevices) {
            char name[20];
            copyDeviceName(device, name, sizeof(name));
            rememberDevice(native, name, rssi);
        }
    }
};



RadarAdvertiseCallbacks g_scanCallbacks;

void ensureBle() {
    if (NimBLEDevice::getInitialized()) {
        return;
    }
    
    NimBLEDevice::init("CardputerFW");
    if (NimBLEDevice::getInitialized()) {
        logger::info("NimBLE: inizializzata, heap=%u", static_cast<unsigned>(ESP.getFreeHeap()));
    } else {
        logger::error("NimBLE: init fallita");
    }
}








navigation::EventData scanWindow(NimBLEScan* scan, uint32_t durationMs,
                                 const std::function<void()>& draw = nullptr) {
    navigation::EventData relevant;
    if (scan == nullptr) {
        return relevant;
    }
    
    
    scan->start(std::max<uint32_t>(1, durationMs / 1000), nullptr, false);
    const uint32_t deadline = millis() + durationMs + 1500;
    uint32_t lastDraw = 0;
    while (millis() < deadline) {
        navigation::update();
        const navigation::EventData ev = navigation::poll();
        if (ev.type == navigation::Event::Back) {
            relevant = ev;
            break;
        }
        if (ev.type == navigation::Event::Select || ev.type == navigation::Event::Left ||
            ev.type == navigation::Event::Right) {
            relevant = ev;
        }
        
        
        if (draw && (millis() - lastDraw) >= 40) {
            lastDraw = millis();
            draw();
        }
        if (!scan->isScanning()) {
            break;
        }
        delay(10);
    }
    if (scan->isScanning()) {
        scan->stop();
    }
    return relevant;
}

void configureScan(NimBLEScan* scan, RadarAdvertiseCallbacks* callbacks, bool active) {
    scan->setAdvertisedDeviceCallbacks(callbacks, true);  
    scan->setActiveScan(active);
    scan->setInterval(100);
    scan->setWindow(100);  
    
    
    scan->setMaxResults(0);
}






void drawArcGauge(int cx, int cy, int radius, float fraction, uint16_t color) {
    constexpr int kSteps = 36;
    constexpr float kStart = 2.356194f;  
    constexpr float kSpan = 4.712389f;   
    fraction = std::max(0.0f, std::min(1.0f, fraction));
    for (int i = 0; i <= kSteps; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(kSteps);
        const float angle = kStart + kSpan * t;
        const int x = cx + static_cast<int>(std::cos(angle) * static_cast<float>(radius));
        const int y = cy + static_cast<int>(std::sin(angle) * static_cast<float>(radius));
        const bool filled = t <= fraction;
        display::g().fillCircle(x, y, filled ? 2 : 1, filled ? color : display::kPanel);
    }
}


void drawSegmentBar(int x, int y, int w, int h, int segments, float fraction, float peak,
                    uint16_t color) {
    const int gap = 2;
    const int segmentWidth = std::max(2, (w - (segments - 1) * gap) / segments);
    const int lit = clampInt(static_cast<int>(fraction * segments + 0.5f), 0, segments);
    for (int i = 0; i < segments; ++i) {
        const int sx = x + i * (segmentWidth + gap);
        const uint16_t fill = (i < lit) ? color : display::kPanel;
        display::g().fillRect(sx, y, segmentWidth, h, fill);
    }
    const int peakIndex = clampInt(static_cast<int>(peak * segments), 0, segments - 1);
    display::g().fillRect(x + peakIndex * (segmentWidth + gap), y - 3, segmentWidth, 2,
                          display::kWhite);
}


void textCenteredAt(int centerX, int y, const std::string& text, uint16_t color,
                    uint8_t font = 0) {
    const int width = display::textWidth(text, font);
    display::text(centerX - width / 2, y, text, color, font);
}

std::string levelLabel(int rssi) {    if (rssi <= kRssiFloor) {
        return "nessun segnale";
    }
    if (rssi > -48) {
        return "HOTSPOT";
    }
    if (rssi > -62) {
        return "vicino";
    }
    if (rssi > -78) {
        return "medio";
    }
    return "lontano";
}

uint16_t levelColor(int rssi) {
    if (rssi > -48) {
        return display::kDanger;
    }
    if (rssi > -62) {
        return display::kWarning;
    }
    if (rssi > -78) {
        return display::kAccent;
    }
    return display::kInfo;
}


int chooseList(const std::string& title, const std::string& parent,
               const std::vector<std::string>& labels, const std::string& hint) {
    if (labels.empty()) {
        return -1;
    }
    constexpr int kHeaderH = 22;
    constexpr int kFooterH = 12;
    constexpr int kRowH = 18;
    const int visible = std::max(1, (display::height() - kHeaderH - kFooterH) / kRowH);
    const int total = static_cast<int>(labels.size());
    int selected = 0;
    int top = 0;

    navigation::waitRelease();
    for (;;) {
        navigation::update();
        const navigation::EventData ev = navigation::poll();
        if (ev.type == navigation::Event::Back) {
            navigation::waitRelease();
            return -1;
        }
        if (ev.type == navigation::Event::Select) {
            navigation::waitRelease();
            return selected;
        }
        if (ev.type == navigation::Event::Up) {
            selected = (selected + total - 1) % total;
        } else if (ev.type == navigation::Event::Down) {
            selected = (selected + 1) % total;
        }
        if (selected < top) {
            top = selected;
        } else if (selected >= top + visible) {
            top = selected - visible + 1;
        }

        display::clear();
        display::header(title, parent);
        std::string rowText;
        for (int row = 0; row < visible; ++row) {
            const int index = top + row;
            if (index >= total) {
                break;
            }
            const int y = kHeaderH + row * kRowH;
            const bool isSelected = (index == selected);
            if (isSelected) {
                display::g().fillRoundRect(2, y + 1, display::width() - 6, kRowH - 2, 3,
                                           display::kAccentDark);
                display::g().fillRect(2, y + 4, 2, kRowH - 8, display::kAccent);
            }
            display::text(10, y + 3, shortenInto(rowText, labels[index], 36),
                          isSelected ? display::kWhite : display::kText, 2);
        }
        const int trackX = display::width() - 4;
        const int trackY = kHeaderH;
        const int trackH = display::height() - kHeaderH - kFooterH;
        display::g().fillRect(trackX, trackY, 3, trackH, display::kPanel);
        if (total > visible) {
            const int thumbH = std::max(10, trackH * visible / total);
            const int thumbY = trackY + (trackH - thumbH) * top / std::max(1, total - visible);
            display::g().fillRect(trackX, thumbY, 3, thumbH, display::kAccent);
        }
        display::footer(hint);
        display::push();
        delay(16);
    }
}





struct DeviceRow {
    std::string label;
    std::string name;
    std::string address;
    uint8_t bytes[6] = {0};
    int rssi = kRssiFloor;
};








constexpr int kDirBins = 24;  

int16_t g_dirRssi[kDirBins];
int g_dirPeakBin = -1;
float g_heading = 0.0f;
bool g_compassOk = false;

void resetDirection() {
    for (int i = 0; i < kDirBins; ++i) {
        g_dirRssi[i] = static_cast<int16_t>(kRssiFloor);
    }
    g_dirPeakBin = -1;
}

void sampleDirection(float headingDeg, int rssi) {
    if (rssi <= kRssiFloor) {
        return;
    }
    int bin = static_cast<int>(headingDeg / (360.0f / static_cast<float>(kDirBins)));
    bin %= kDirBins;
    if (bin < 0) {
        bin += kDirBins;
    }
    if (rssi > g_dirRssi[bin]) {
        g_dirRssi[bin] = static_cast<int16_t>(rssi);
    }
    int best = -1;
    int bestRssi = kRssiFloor;
    for (int i = 0; i < kDirBins; ++i) {
        if (g_dirRssi[i] > bestRssi) {
            bestRssi = g_dirRssi[i];
            best = i;
        }
    }
    g_dirPeakBin = best;
}

int directionCoverage() {
    int used = 0;
    for (int i = 0; i < kDirBins; ++i) {
        if (g_dirRssi[i] > kRssiFloor) {
            ++used;
        }
    }
    return used * 100 / kDirBins;
}

float peakHeading() {
    if (g_dirPeakBin < 0) {
        return -1.0f;
    }
    return (static_cast<float>(g_dirPeakBin) + 0.5f) *
           (360.0f / static_cast<float>(kDirBins));
}





int beepIntervalMs(int level, int rssi) {
    const float slope = 8.0f - static_cast<float>(clampInt(level, 1, 5) - 1) * 1.5f;
    const float raw = 20.0f + static_cast<float>(kRssiCeil - rssi) * slope;
    return clampInt(static_cast<int>(raw + 0.5f), 20, 900);
}

void drawFinderFrame(const std::string& name, const std::string& address, int rssi, int trend,
                     float peakFraction, bool linkLost, bool sound, uint32_t hits) {
    display::clear();
    display::header("Find BLE", "Radar");

    const uint16_t color = linkLost ? display::kTextDim : levelColor(rssi);
    static std::string shortName;
    display::text(6, 25, shortenInto(shortName, name, 16), display::kText, 2);
    display::text(6, 41, address, display::kTextDim, 0);

    if (rssi <= kRssiFloor) {
        display::text(6, 52, "--", color, 4);
    } else {
        textFormat(6, 52, color, 4, "%d", rssi);
    }
    display::text(6, 84, "dBm", display::kTextDim, 0);

    const float meters = rssiToMeters(rssi);
    if (meters >= kMaxRangeMeters) {
        textFormat(44, 84, linkLost ? display::kTextDim : display::kText, 2,
                   "> %.0f m", static_cast<double>(kMaxRangeMeters));
    } else {
        textFormat(44, 84, linkLost ? display::kTextDim : display::kText, 2,
                   "~ %.1f m", static_cast<double>(meters));
    }

    std::string trendText = "-- stabile --";
    uint16_t trendColor = display::kTextDim;
    if (linkLost) {
        trendText = "SEGNALE PERSO";
        trendColor = display::kDanger;
    } else if (rssi > -48) {
        trendText = "!! HOTSPOT !!";
        trendColor = display::kDanger;
    } else if (trend > 2) {
        trendText = "WARMER >>";
        trendColor = display::kAccent;
    } else if (trend < -2) {
        trendText = "<< COLDER";
        trendColor = display::kInfo;
    }
    display::text(6, 100, trendText, trendColor, 2);

    
    const int cx = 182;
    const int cy = 66;
    const int radius = 40;
    display::g().drawCircle(cx, cy, radius, display::kPanel);
    display::g().drawCircle(cx, cy, radius - 12, display::kPanel);

    
    for (int deg = 0; deg < 360; deg += 45) {
        const float angle =
            (static_cast<float>(deg) - g_heading) * 0.0174533f - 1.5707963f;
        const int x1 = cx + static_cast<int>(std::cos(angle) * (radius - 5));
        const int y1 = cy + static_cast<int>(std::sin(angle) * (radius - 5));
        const int x2 = cx + static_cast<int>(std::cos(angle) * radius);
        const int y2 = cy + static_cast<int>(std::sin(angle) * radius);
        display::g().drawLine(x1, y1, x2, y2, display::kTextDim);
    }
    
    display::g().fillTriangle(cx, cy - radius - 7, cx - 4, cy - radius + 1, cx + 4,
                              cy - radius + 1, display::kNeoYellow);

    if (!g_compassOk) {
        textCenteredAt(cx, cy - 12, "IMU", display::kDanger, 0);
        textCenteredAt(cx, cy - 2, "assente", display::kTextDim, 0);
    } else if (g_dirPeakBin < 0) {
        textCenteredAt(cx, cy - 12, "ruota su", display::kTextDim, 0);
        textCenteredAt(cx, cy - 2, "te stesso", display::kTextDim, 0);
    } else {
        float delta = peakHeading() - g_heading;
        while (delta > 180.0f) {
            delta -= 360.0f;
        }
        while (delta < -180.0f) {
            delta += 360.0f;
        }
        const bool aligned = std::fabs(delta) < 20.0f;
        const uint16_t needleColor = aligned ? display::kAccent : display::kNeoOrange;
        const float angle = delta * 0.0174533f - 1.5707963f;
        const int nx = cx + static_cast<int>(std::cos(angle) * (radius - 6));
        const int ny = cy + static_cast<int>(std::sin(angle) * (radius - 6));
        display::g().drawLine(cx, cy, nx, ny, needleColor);
        display::g().fillCircle(nx, ny, 3, needleColor);
        display::g().fillCircle(cx, cy, 2, display::kWhite);
        textCenteredAt(cx, cy + 16, aligned ? "LOCKED" : "segui freccia",
                       aligned ? display::kAccent : display::kTextDim, 0);
        textCenteredFormat(cy + 26, display::kTextDim, 0, "%d%% giro",
                           directionCoverage());
    }

    const float fraction = linkLost ? 0.0f : rssiToFraction(rssi);
    drawSegmentBar(6, 118, 128, 4, kFinderSegments, fraction, peakFraction, color);
    display::text(140, 112, sound ? "audio ON" : "audio OFF", display::kTextDim, 0);
    textFormat(196, 112, display::kTextDim, 0, "hit %u",
               static_cast<unsigned>(hits));
    static std::string footerHint;
    char footerBuffer[40];
    std::snprintf(footerBuffer, sizeof(footerBuffer),
                  "ENTER=muto  ESC=stop  S%u",
                  static_cast<unsigned>(config::radarSensitivity()));
    footerHint.assign(footerBuffer);
    display::footer(footerHint);
    display::push();
}

void runBleFinder() {
    powertimer::Hold hold;  
    ensureBle();
    NimBLEScan* scan = NimBLEDevice::getScan();
    if (scan == nullptr) {
        ui::message("Find BLE", {"!NimBLE non disponibile."}, "Radar");
        return;
    }

    
    resetDevices();
    g_hasTarget = false;
    g_countAdverts = false;
    g_trackDevices = true;
    configureScan(scan, &g_scanCallbacks, true);

    navigation::waitRelease();
    uint32_t started = millis();
    uint32_t lastDraw = 0;
    while (millis() - started < 6000) {
        navigation::update();
        if (navigation::poll().type == navigation::Event::Back) {
            g_trackDevices = false;
            scan->stop();
            return;
        }
        
        if (scanWindow(scan, 800).type == navigation::Event::Back) {
            g_trackDevices = false;
            scan->stop();
            return;
        }
        if (millis() - lastDraw > 150) {
            lastDraw = millis();
            const int elapsed = static_cast<int>(millis() - started);
            display::clear();
            display::header("Find BLE", "Radar");
            display::textCentered(38, "Ricerca dispositivi BLE", display::kAccent, 2);
            display::progressBar(20, 62, 200, 8, static_cast<float>(elapsed) / 5000.0f,
                                 display::kInfo);
            const int found = snapshotDevices(g_deviceSnapshot, kMaxDevices);
            textCenteredFormat(80, display::kText, 2, "Trovati: %d", found);
            display::footer("ESC = annulla");
            display::push();
        }
    }
    g_trackDevices = false;
    scan->stop();

    const int found = snapshotDevices(g_deviceSnapshot, kMaxDevices);
    if (found == 0) {
        ui::message("Find BLE", {"!Nessun dispositivo rilevato.", "Avvicinati a un beacon o tag."},
                    "Radar");
        return;
    }

    std::vector<DeviceRow> rows;
    rows.reserve(static_cast<size_t>(found));
    char labelBuffer[48];
    std::string shortName;
    for (int i = 0; i < found; ++i) {
        if (!g_deviceSnapshot[i].used) {
            continue;
        }
        DeviceRow row;
        row.name = g_deviceSnapshot[i].name;
        row.address = g_deviceSnapshot[i].address;
        row.rssi = g_deviceSnapshot[i].rssi;
        std::memcpy(row.bytes, g_deviceSnapshot[i].bytes, 6);
        std::snprintf(labelBuffer, sizeof(labelBuffer), "%s  %ddBm",
                      shortenInto(shortName, g_deviceSnapshot[i].name, 18).c_str(),
                      row.rssi);
        row.label = labelBuffer;
        rows.push_back(row);
    }
    std::sort(rows.begin(), rows.end(),
              [](const DeviceRow& a, const DeviceRow& b) { return a.rssi > b.rssi; });

    std::vector<std::string> labels;
    labels.reserve(rows.size());
    for (const auto& row : rows) {
        labels.push_back(row.label);
    }
    const int choice = chooseList("Target BLE", "Radar", labels, "ENTER=traccia  `=annulla");
    if (choice < 0) {
        return;
    }

    
    const DeviceRow target = rows[static_cast<size_t>(choice)];
    std::memcpy(g_targetAddr, target.bytes, 6);
    g_hasTarget = true;
    g_targetRssi = kRssiFloor;
    g_targetHits = 0;
    g_targetLastMs = 0;
    g_trackDevices = false;
    configureScan(scan, &g_scanCallbacks, false);  

    int ema = kRssiFloor;
    int previousEma = kRssiFloor;
    int trend = 0;
    float peak = 0.0f;
    bool sound = true;
    uint32_t nextTrend = millis() + 900;
    uint32_t nextBeep = 0;
    uint32_t lastHeapLog = millis();

    navigation::waitRelease();

    
    
    
    g_compassOk = compass::begin();
    resetDirection();
    g_heading = 0.0f;
    if (!g_compassOk) {
        ui::message("Find BLE",
                    {"!Bussola non disponibile.", "Senza IMU resta solo la stima", "di distanza (hot/cold)."},
                    "Radar");
    }

    for (;;) {
        navigation::update();
        const navigation::EventData ev = navigation::poll();
        if (ev.type == navigation::Event::Back) {
            break;
        }
        if (ev.type == navigation::Event::Select) {
            sound = !sound;
            navigation::waitRelease();
        }

        const int sample = g_targetRssi;
        g_targetRssi = kRssiFloor;

        
        
        const auto drawFrame = [&]() {
            if (g_compassOk) {
                compass::update();
                g_heading = compass::heading();
            }
            const uint32_t t = millis();
            const bool lost = (g_targetLastMs == 0) ||
                              (t - g_targetLastMs > kFinderLinkTimeoutMs);
            drawFinderFrame(target.name, target.address,
                            (ema <= kRssiFloor) ? kRssiFloor : ema, trend, peak, lost, sound,
                            g_targetHits);
        };

        
        
        drawFrame();
        const navigation::EventData windowEvent =
            scanWindow(scan, kFinderSliceMs, drawFrame);
        if (windowEvent.type == navigation::Event::Back) {
            break;
        }
        if (windowEvent.type == navigation::Event::Select) {
            sound = !sound;
        }

        const bool heard = sample > kRssiFloor;
        if (heard) {
            if (ema <= kRssiFloor) {
                ema = sample;
            } else {
                ema = (ema * 3 + sample) / 4;  
            }
            peak = std::max(peak, rssiToFraction(sample));
            
            
            if (g_compassOk) {
                compass::update();
                sampleDirection(compass::heading(), sample);
            }
        } else {
            peak *= 0.985f;  
        }

        const uint32_t now = millis();
        if (now >= nextTrend) {
            trend = (ema > kRssiFloor) ? (ema - previousEma) : 0;
            if (previousEma <= kRssiFloor) {
                trend = 0;
            }
            previousEma = ema;
            nextTrend = now + 900;
        }

        
        
        
        if (sound && heard && now >= nextBeep) {
            const float fraction = rssiToFraction(ema);
            
            
            const uint32_t interval =
                static_cast<uint32_t>(beepIntervalMs(config::radarSensitivity(), ema));
            float delta = peakHeading() - g_heading;
            while (delta > 180.0f) {
                delta -= 360.0f;
            }
            while (delta < -180.0f) {
                delta += 360.0f;
            }
            const bool aligned = (g_dirPeakBin >= 0) && (std::fabs(delta) < 20.0f);
            const float tone = aligned ? 2600.0f : (700.0f + fraction * 1600.0f);
            M5Cardputer.Speaker.tone(tone, 7);
            nextBeep = now + (aligned ? std::max<uint32_t>(12, interval / 2) : interval);
        }

        if (now - lastHeapLog > 30000) {
            lastHeapLog = now;
            logger::info("Radar finder: heap=%u B", static_cast<unsigned>(ESP.getFreeHeap()));
        }
        
    }

    g_hasTarget = false;
    scan->stop();
    navigation::waitRelease();
    
    
}





uint32_t hashAddress(const char* text) {
    uint32_t hash = 2166136261u;  
    for (const char* p = text; *p != '\0'; ++p) {
        hash ^= static_cast<uint8_t>(*p);
        hash *= 16777619u;
    }
    return hash;
}

void drawPpi(const BleDevice* devices, int count, uint32_t sweepMs) {
    display::clear();
    display::header("Radar BLE", "Radar");

    const int cx = 62;
    const int cy = 74;
    const int radius = 46;

    display::g().drawCircle(cx, cy, radius, display::kPanel);
    display::g().drawCircle(cx, cy, radius * 2 / 3, display::kPanel);
    display::g().drawCircle(cx, cy, radius / 3, display::kPanel);
    display::g().drawFastHLine(cx - radius, cy, radius * 2, display::kPanel);
    display::g().drawFastVLine(cx, cy - radius, radius * 2, display::kPanel);

    
    const float sweepAngle = static_cast<float>(sweepMs % 3000) / 3000.0f * 6.283185f;
    for (int trail = 0; trail < 4; ++trail) {
        const float angle = sweepAngle - static_cast<float>(trail) * 0.12f;
        const uint16_t color = (trail == 0) ? display::kAccent : display::kAccentDark;
        display::g().drawLine(cx, cy, cx + static_cast<int>(std::cos(angle) * radius),
                              cy + static_cast<int>(std::sin(angle) * radius), color);
    }

    const uint32_t now = millis();
    int active = 0;
    for (int i = 0; i < count; ++i) {
        if (!devices[i].used) {
            continue;
        }
        const uint32_t age = now - devices[i].lastSeenMs;
        if (age > kRadarBlipTtlMs) {
            continue;
        }
        ++active;
        const float fraction = rssiToFraction(devices[i].rssi);
        
        
        const float angle =
            (static_cast<float>(hashAddress(devices[i].address) % 360) - g_heading) * 0.0174533f;
        const int distance = static_cast<int>((1.0f - fraction) * radius) + 6;
        const int x = cx + static_cast<int>(std::cos(angle) * distance);
        const int y = cy + static_cast<int>(std::sin(angle) * distance);
        const bool fresh = age < 3000;
        display::g().fillCircle(x, y, fresh ? 2 : 1,
                                fresh ? levelColor(devices[i].rssi) : display::kTextDim);
        if (fresh) {
            display::g().drawCircle(x, y, 3, levelColor(devices[i].rssi));
        }
    }
    display::g().fillCircle(cx, cy, 2, display::kNeoYellow);

    textFormat(112, 24, display::kAccent, 2, "attivi %d", active);
    int y = 44;
    int shown = 0;
    std::string shortName;
    for (int i = 0; i < count && shown < 4; ++i) {
        if (!devices[i].used || (now - devices[i].lastSeenMs) > kRadarBlipTtlMs) {
            continue;
        }
        display::text(112, y, shortenInto(shortName, devices[i].name, 16),
                      display::kText, 0);
        textFormat(112, y + 9, levelColor(devices[i].rssi), 0, "%ddBm  %.1fm",
                   devices[i].rssi,
                   static_cast<double>(rssiToMeters(devices[i].rssi)));
        y += 20;
        ++shown;
    }
    if (shown == 0) {
        display::text(112, 60, "nessun blip", display::kTextDim, 0);
    }
    display::footer("ESC = stop");
    display::push();
}

void runBleRadar() {
    powertimer::Hold hold;  
    ensureBle();
    NimBLEScan* scan = NimBLEDevice::getScan();
    if (scan == nullptr) {
        ui::message("Radar BLE", {"!NimBLE non disponibile."}, "Radar");
        return;
    }

    resetDevices();
    g_hasTarget = false;
    g_countAdverts = false;
    g_trackDevices = true;
    configureScan(scan, &g_scanCallbacks, false);
    
    g_compassOk = compass::begin();

    uint32_t nextPrune = millis() + 5000;
    navigation::waitRelease();
    for (;;) {
        navigation::update();
        if (navigation::poll().type == navigation::Event::Back) {
            break;
        }
        
        
        
        const auto drawFrame = [&]() {
            if (g_compassOk) {
                compass::update();
                g_heading = compass::heading();
            }
            const int count = snapshotDevices(g_deviceSnapshot, kMaxDevices);
            drawPpi(g_deviceSnapshot, count, millis());
        };
        drawFrame();
        if (scanWindow(scan, kRadarSliceMs, drawFrame).type == navigation::Event::Back) {
            break;
        }
        if (millis() >= nextPrune) {
            nextPrune = millis() + 5000;
            pruneDevices(kRadarBlipTtlMs);
        }
    }

    g_trackDevices = false;
    scan->stop();
    navigation::waitRelease();
    
}












volatile uint32_t g_wifiWindowFrames = 0;
volatile bool g_sniffing = false;

void wifiSnifferCallback(void* buffer, wifi_promiscuous_pkt_type_t type) {
    if (!g_sniffing || buffer == nullptr) {
        return;
    }
    (void)type;
    ++g_wifiWindowFrames;
}

struct BandReading {
    float wifiPps[kWifiChannelCount] = {0.0f};
    float wifiPeak[kWifiChannelCount] = {0.0f};
    float bleChannelPps[3] = {0.0f};
    float bleChannelPeak[3] = {0.0f};
    float totalWifiPps = 0.0f;
    uint32_t wifiMs = 0;
    uint32_t bleMs = 0;
    uint32_t advTotal = 0;
};

bool beginSniffer() {
    WiFi.persistent(false);
    WiFi.mode(WIFI_STA);
    WiFi.disconnect();
    delay(120);

    wifi_promiscuous_filter_t filter = {};
    filter.filter_mask =
        WIFI_PROMIS_FILTER_MASK_MGMT | WIFI_PROMIS_FILTER_MASK_CTRL | WIFI_PROMIS_FILTER_MASK_DATA;
    if (esp_wifi_set_promiscuous_filter(&filter) != ESP_OK) {
        return false;
    }
    if (esp_wifi_set_promiscuous_rx_cb(&wifiSnifferCallback) != ESP_OK) {
        return false;
    }
    return true;
}



bool setSnifferActive(bool active) {
    if (esp_wifi_set_promiscuous(active) != ESP_OK) {
        return false;
    }
    g_sniffing = active;
    return true;
}

void endSniffer() {
    g_sniffing = false;
    esp_wifi_set_promiscuous(false);
    WiFi.mode(WIFI_OFF);
}

int bandFrequencyToX(float mhz, int left, int right) {
    const float t = (mhz - kBandFreqMin) / (kBandFreqMax - kBandFreqMin);
    return left + static_cast<int>(t * static_cast<float>(right - left));
}

void drawBandChart(const BandReading& reading, int activeChannel, bool blePhase,
                   bool coexisting) {
    display::clear();
    display::header("Banda 2.4 GHz", "Radar");

    constexpr int kLeft = 6;
    constexpr int kRight = 234;
    constexpr int kBase = 80;
    constexpr int kMaxHeight = 42;

    float scale = 0.5f;
    for (int i = 0; i < kWifiChannelCount; ++i) {
        scale = std::max(scale, reading.wifiPps[i]);
    }
    for (int i = 0; i < 3; ++i) {
        scale = std::max(scale, reading.bleChannelPps[i]);
    }

    display::g().drawFastHLine(kLeft, kBase, kRight - kLeft, display::kPanel);
    for (uint8_t channel = 1; channel <= kWifiChannelCount; ++channel) {
        const int x = bandFrequencyToX(2407.0f + 5.0f * channel, kLeft, kRight);
        const float value = reading.wifiPps[channel - 1];
        const float peak = reading.wifiPeak[channel - 1];
        const int height = clampInt(static_cast<int>(value / scale * kMaxHeight), 0, kMaxHeight);
        const int peakHeight = clampInt(static_cast<int>(peak / scale * kMaxHeight), 0, kMaxHeight);
        const uint16_t color = height > kMaxHeight * 2 / 3
                                   ? display::kDanger
                                   : (height > kMaxHeight / 3 ? display::kWarning
                                                              : display::kAccent);
        display::g().fillRect(x - 3, kBase - height, 6, height, color);
        display::g().drawFastHLine(x - 3, kBase - peakHeight - 1, 6, display::kWhite);
        
        
        if (!blePhase && channel == activeChannel) {
            display::g().drawRect(x - 4, kBase - kMaxHeight - 2, 8, kMaxHeight + 3,
                                  display::kNeoYellow);
            display::g().fillRect(x - 1, kBase + 1, 3, 3, display::kNeoYellow);
        }
    }
    
    
    
    for (int i = 0; i < 3; ++i) {
        const int x = bandFrequencyToX(kBleAdvFreqMhz[i], kLeft, kRight);
        const float value = reading.bleChannelPps[i];
        const float peak = reading.bleChannelPeak[i];
        const int height = clampInt(static_cast<int>(value / scale * kMaxHeight), 0, kMaxHeight);
        const int peakHeight = clampInt(static_cast<int>(peak / scale * kMaxHeight), 0, kMaxHeight);
        display::g().fillRect(x - 1, kBase - height, 3, height, display::kNeoCyan);
        display::g().drawFastVLine(x, kBase, 4, display::kNeoCyan);
        display::g().drawFastHLine(x - 2, kBase - peakHeight - 1, 5, display::kWhite);
        if (blePhase) {
            display::g().drawRect(x - 3, kBase - kMaxHeight - 2, 6, kMaxHeight + 3,
                                  display::kNeoCyan);
        }
        textFormat(x - 4, 24, display::kNeoCyan, 0, "%d", 37 + i);
    }

    display::text(6, kBase + 4, "WiFi ch 1", display::kTextDim, 0);
    display::text(96, kBase + 4, "6", display::kTextDim, 0);
    display::text(186, kBase + 4, "11", display::kTextDim, 0);
    display::text(212, kBase + 4, "13", display::kTextDim, 0);

    if (blePhase) {
        display::text(6, 94, "fase BLE", display::kNeoCyan, 0);
    } else {
        textFormat(6, 94, display::kNeoYellow, 0, "WiFi ch %d/13", activeChannel);
    }
    display::text(86, 94, "BLE 37/38/39 stimati", display::kTextDim, 0);
    display::text(206, 94, "peak", display::kWhite, 0);

    const uint32_t totalMs = std::max<uint32_t>(1, reading.wifiMs + reading.bleMs);
    const int wifiShare = static_cast<int>(reading.wifiMs * 100 / totalMs);
    const int bleShare = 100 - wifiShare;
    textFormat(6, 104, coexisting ? display::kWarning : display::kText, 0,
               "TDM  WiFi %d%%  BLE %d%%", wifiShare, bleShare);

    const uint32_t advPerSecond = reading.advTotal * 1000 / std::max<uint32_t>(1, reading.bleMs);
    textFormat(6, 114, display::kAccent, 0, "wifi %d fr/s",
               static_cast<int>(reading.totalWifiPps));
    textFormat(112, 114, display::kNeoCyan, 0, "adv %u/s",
               static_cast<unsigned>(advPerSecond));
    display::text(178, 114, coexisting ? "radio unica" : "sequenziale", display::kTextDim, 0);
    display::footer("ESC = stop");
    display::push();
}

void runBand() {
    powertimer::Hold hold;  
    if (!beginSniffer()) {
        endSniffer();
        ui::message("Banda 2.4 GHz", {"!Sniffer Wi-Fi non disponibile."}, "Radar");
        return;
    }
    ensureBle();
    NimBLEScan* scan = NimBLEDevice::getScan();
    if (scan != nullptr) {
        g_trackDevices = false;
        g_hasTarget = false;
        configureScan(scan, &g_scanCallbacks, false);
    }

    
    
    
    
    BandReading reading;
    int channel = 1;
    bool blePhase = false;
    uint32_t phaseStart = millis();

    setSnifferActive(true);
    esp_wifi_set_channel(static_cast<uint8_t>(channel), WIFI_SECOND_CHAN_NONE);
    g_wifiWindowFrames = 0;
    reading.wifiMs = 0;
    reading.bleMs = 0;

    navigation::waitRelease();
    for (;;) {
        navigation::update();
        if (navigation::poll().type == navigation::Event::Back) {
            break;
        }
        const uint32_t now = millis();

        if (!blePhase) {
            if (now - phaseStart >= kWifiDwellMs) {
                const uint32_t elapsed = std::max<uint32_t>(1, now - phaseStart);
                reading.wifiPps[channel - 1] = static_cast<float>(g_wifiWindowFrames) * 1000.0f /
                                               static_cast<float>(elapsed);
                reading.wifiMs += elapsed;
                ++channel;
                if (channel > kWifiChannelCount) {
                    
                    setSnifferActive(false);
                    blePhase = true;
                    g_advertCount = 0;
                    g_countAdverts = true;
                    if (scan != nullptr) {
                        
                        
                        scan->start(1, nullptr, false);
                    }
                    phaseStart = now;
                } else {
                    esp_wifi_set_channel(static_cast<uint8_t>(channel), WIFI_SECOND_CHAN_NONE);
                    g_wifiWindowFrames = 0;
                    phaseStart = now;
                }
            }
        } else if (now - phaseStart >= kBleBandSliceMs) {
            if (scan != nullptr) {
                scan->stop();
            }
            g_countAdverts = false;
            const uint32_t elapsed = std::max<uint32_t>(1, now - phaseStart);
            reading.advTotal = g_advertCount;
            reading.bleMs += elapsed;
            const float advPerSecond =
                static_cast<float>(g_advertCount) * 1000.0f / static_cast<float>(elapsed);
            for (int i = 0; i < 3; ++i) {
                reading.bleChannelPps[i] = advPerSecond;
            }
            for (int i = 0; i < kWifiChannelCount; ++i) {
                reading.wifiPeak[i] = std::max(reading.wifiPps[i], reading.wifiPeak[i] * 0.92f);
            }
            for (int i = 0; i < 3; ++i) {
                reading.bleChannelPeak[i] =
                    std::max(reading.bleChannelPps[i], reading.bleChannelPeak[i] * 0.92f);
            }
            reading.totalWifiPps = 0.0f;
            for (int i = 0; i < kWifiChannelCount; ++i) {
                reading.totalWifiPps += reading.wifiPps[i];
            }
            
            blePhase = false;
            channel = 1;
            reading.wifiMs = 0;
            reading.bleMs = 0;
            setSnifferActive(true);
            esp_wifi_set_channel(static_cast<uint8_t>(channel), WIFI_SECOND_CHAN_NONE);
            g_wifiWindowFrames = 0;
            phaseStart = millis();
        }

        drawBandChart(reading, blePhase ? -1 : channel, blePhase, true);
        delay(25);
    }

    endSniffer();
    if (scan != nullptr) {
        scan->stop();
    }
    navigation::waitRelease();
}













#if ENABLE_RADAR_CSI

volatile uint32_t g_csiFrames = 0;
volatile int32_t g_csiEnergy = 0;
volatile int8_t g_csiRssi = 0;
volatile uint32_t g_csiLastMs = 0;

void csiCallback(void* context, wifi_csi_info_t* info) {
    (void)context;
    if (info == nullptr || info->buf == nullptr || info->len < 8) {
        return;
    }
    const int pairs = static_cast<int>(info->len) / 2;
    const int stride = (pairs > 16) ? pairs / 16 : 1;
    int32_t sum = 0;
    for (int i = 0; i < pairs; i += stride) {
        const int re = static_cast<int>(info->buf[2 * i]);
        const int im = static_cast<int>(info->buf[2 * i + 1]);
        sum += (re < 0 ? -re : re) + (im < 0 ? -im : im);
    }
    g_csiEnergy = sum;
    g_csiRssi = info->rx_ctrl.rssi;
    g_csiLastMs = millis();
    ++g_csiFrames;
}

bool beginCsi(uint8_t channel) {
    WiFi.persistent(false);
    WiFi.mode(WIFI_STA);
    WiFi.disconnect();
    delay(120);

    wifi_promiscuous_filter_t filter = {};
    filter.filter_mask = WIFI_PROMIS_FILTER_MASK_MGMT | WIFI_PROMIS_FILTER_MASK_DATA;
    esp_wifi_set_promiscuous_filter(&filter);
    esp_wifi_set_promiscuous(true);
    esp_wifi_set_channel(channel, WIFI_SECOND_CHAN_NONE);

    wifi_csi_config_t config = {};
    config.lltf_en = true;
    config.htltf_en = false;
    config.stbc_htltf2_en = false;
    config.ltf_merge_en = true;
    config.channel_filter_en = false;
    config.manu_scale = false;
    config.shift = 0;

    if (esp_wifi_set_csi_config(&config) != ESP_OK) {
        return false;
    }
    if (esp_wifi_set_csi_rx_cb(&csiCallback, nullptr) != ESP_OK) {
        return false;
    }
    if (esp_wifi_set_csi(true) != ESP_OK) {
        return false;
    }
    g_csiFrames = 0;
    g_csiLastMs = 0;
    return true;
}

void endCsi() {
    esp_wifi_set_csi(false);
    esp_wifi_set_csi_rx_cb(nullptr, nullptr);
    esp_wifi_set_promiscuous(false);
    WiFi.mode(WIFI_OFF);
}

void drawCsi(int channel, bool calibrating, int progressPercent, float energy, float baseline,
             float threshold, float motion, uint32_t frames, int rssi) {
    display::clear();
    display::header("Presenza CSI", "Radar");

    const int cx = 62;
    const int cy = 72;
    const float normalized = std::max(0.0f, std::min(1.0f, motion));
    const int radius = 12 + static_cast<int>(normalized * 34.0f);

    display::g().drawCircle(cx, cy, 46, display::kPanel);
    display::g().drawCircle(cx, cy, 30, display::kPanel);
    display::g().drawCircle(cx, cy, 14, display::kPanel);
    const uint16_t waveColor = normalized > 0.6f
                                   ? display::kDanger
                                   : (normalized > 0.3f ? display::kWarning
                                                        : display::kAccent);
    display::g().drawCircle(cx, cy, radius, waveColor);
    if (normalized > 0.25f) {
        display::g().drawCircle(cx, cy, radius - 8, waveColor);
        display::g().drawCircle(cx, cy, radius - 16, waveColor);
    }
    display::g().fillCircle(cx, cy, 3, display::kNeoYellow);

    if (calibrating) {
        display::text(112, 30, "calibrazione", display::kWarning, 2);
        textFormat(112, 50, display::kText, 4, "%d%%", progressPercent);
        display::text(112, 82, "ambiente vuoto", display::kTextDim, 0);
        textFormat(112, 94, display::kTextDim, 0, "ch %d", channel);
        display::footer("ESC = annulla");
        display::push();
        return;
    }

    const char* state = normalized > 0.6f ? "MOVIMENTO" : (normalized > 0.3f ? "variazione"
                                                                             : "quiete");
    display::text(112, 26, state, waveColor, 2);
    textFormat(112, 46, display::kText, 0, "energia %d%%",
               static_cast<int>(normalized * 100.0f));
    textFormat(112, 58, display::kTextDim, 0, "soglia %.1f",
               static_cast<double>(threshold));
    textFormat(112, 70, display::kTextDim, 0, "base %.1f",
               static_cast<double>(baseline));
    textFormat(112, 82, display::kTextDim, 0, "energia %.1f",
               static_cast<double>(energy));
    textFormat(112, 94, display::kTextDim, 0, "rssi %d dBm", rssi);
    textFormat(112, 106, display::kTextDim, 0, "frame %u  ch %d",
               static_cast<unsigned>(frames), channel);
    display::footer("ENTER=ricalibra  ,/=canale  ESC=stop");
    display::push();
}

void runCsi() {
    powertimer::Hold hold;  
    uint8_t channel = 6;
    bool calibrating = true;
    uint32_t calibrationStart = millis();
    float baselineSum = 0.0f;
    float baselineSqSum = 0.0f;
    int baselineCount = 0;
    float baseline = 0.0f;
    float deviation = 1.0f;
    float ema = 0.0f;
    float motion = 0.0f;

    if (!beginCsi(channel)) {
        endCsi();
        ui::message("Presenza CSI",
                    {"!CSI non attivabile su questo core.", "Verifica ENABLE_RADAR_CSI e il supporto",
                     "del driver Wi-Fi per la CSI."},
                    "Radar");
        return;
    }

    navigation::waitRelease();
    uint32_t nextSample = 0;
    for (;;) {
        navigation::update();
        const navigation::EventData ev = navigation::poll();
        if (ev.type == navigation::Event::Back) {
            break;
        }
        if (ev.type == navigation::Event::Select) {
            calibrating = true;
            calibrationStart = millis();
            baselineSum = 0.0f;
            baselineSqSum = 0.0f;
            baselineCount = 0;
            motion = 0.0f;
            navigation::waitRelease();
        }
        if (ev.type == navigation::Event::Left || ev.type == navigation::Event::Right) {
            const int delta = (ev.type == navigation::Event::Right) ? 1 : -1;
            channel = static_cast<uint8_t>(clampInt(static_cast<int>(channel) + delta, 1, 13));
            endCsi();
            if (!beginCsi(channel)) {
                ui::message("Presenza CSI", {"!CSI non riattivabile sul canale."}, "Radar");
                break;
            }
            calibrating = true;
            calibrationStart = millis();
            baselineSum = 0.0f;
            baselineSqSum = 0.0f;
            baselineCount = 0;
        }

        const uint32_t now = millis();
        if (now >= nextSample) {
            nextSample = now + 40;  
            
            
            const bool stale =
                (g_csiLastMs == 0) || (now - g_csiLastMs > 1000);
            const float energy = stale ? 0.0f : static_cast<float>(g_csiEnergy);
            if (energy > 0.0f) {
                ema = (ema <= 0.0f) ? energy : (ema * 0.85f + energy * 0.15f);
            }
            if (calibrating) {
                if (ema > 0.0f && (now - calibrationStart) > 1500) {
                    baselineSum += ema;
                    baselineSqSum += ema * ema;
                    ++baselineCount;
                }
                if (now - calibrationStart >= kCsiCalibrationMs) {
                    calibrating = false;
                    if (baselineCount > 4) {
                        baseline = baselineSum / static_cast<float>(baselineCount);
                        const float variance =
                            std::max(0.0f, baselineSqSum / static_cast<float>(baselineCount) -
                                               baseline * baseline);
                        deviation = std::sqrt(variance) + 0.5f;
                    } else {
                        baseline = ema;
                        deviation = 1.0f;
                    }
                    logger::info("CSI: base=%.1f dev=%.2f", static_cast<double>(baseline),
                                 static_cast<double>(deviation));
                }
            } else if (baseline > 0.0f) {
                const float delta = ema - baseline;
                
                
                if (std::fabs(delta) < deviation * 6.0f) {
                    motion = motion * 0.9f + std::min(1.0f, std::fabs(delta) / (deviation * 6.0f)) * 0.1f;
                } else {
                    motion *= 0.9f;
                }
            }
        }

        const int progress = calibrating
                                 ? clampInt(static_cast<int>((now - calibrationStart) * 100 /
                                                             kCsiCalibrationMs),
                                            0, 100)
                                 : 100;
        drawCsi(channel, calibrating, progress, ema, baseline, deviation * 6.0f, motion, g_csiFrames,
                static_cast<int>(g_csiRssi));
        delay(10);
    }

    endCsi();
    navigation::waitRelease();
}

#endif  







void runSensitivity() {
    navigation::waitRelease();
    for (;;) {
        const int level = config::radarSensitivity();
        display::clear();
        display::header("Sensibilita radar", "Radar");
        textCenteredFormat(26, display::kAccent, 2, "livello %d/5", level);
        textCenteredFormat(50, display::kText, 0, "tic ogni %d ms  (-70 dBm)",
                           beepIntervalMs(level, -70));
        textCenteredFormat(62, display::kText, 0, "tic ogni %d ms  (-55 dBm)",
                           beepIntervalMs(level, -55));
        textCenteredFormat(74, display::kText, 0, "tic ogni %d ms  (-40 dBm)",
                           beepIntervalMs(level, -40));
        display::textCentered(94, "1 = solo da vicino   5 = molto reattivo",
                              display::kTextDim, 0);
        display::textCentered(108, ", / = cambia", display::kText, 0);
        display::footer("ENTER/ESC = salva e torna");
        display::push();

        const navigation::EventData ev = navigation::poll();
        if (ev.type == navigation::Event::Back || ev.type == navigation::Event::Select) {
            break;
        }
        if (ev.type == navigation::Event::Left || ev.type == navigation::Event::Right) {
            int value = level + ((ev.type == navigation::Event::Right) ? 1 : -1);
            if (value < 1) {
                value = 5;
            } else if (value > 5) {
                value = 1;
            }
            config::setRadarSensitivity(static_cast<uint8_t>(value));
        }
        delay(25);
    }
    navigation::waitRelease();
}

void showRadioInfo() {
    std::vector<std::string> lines;
    lines.push_back(">Radar: passivo (nessuna TX)");
    lines.push_back("Wi-Fi: canali 1..13, BLE: 37/38/39");
    lines.push_back("Radio unica 2.4 GHz: misura in TDM");
#if ENABLE_RADAR_CSI
    lines.push_back(">CSI: compilata (sperimentale)");
#else
    lines.push_back("!CSI: non compilata");
#endif
    lines.push_back("Heap libero: " + std::to_string(ESP.getFreeHeap() / 1024) + " KB");
    lines.push_back(std::string("NimBLE: ") +
                    (NimBLEDevice::getInitialized() ? "attiva" : "spenta"));
    ui::message("Info radio", lines, "Radar");
}

}  

void runMenu() {
    MenuManager menu("Radar", "Menu principale");
    menu.addItem("Find BLE", "ble", [] { runBleFinder(); });
    menu.addItem("Radar BLE", "scan", [] { runBleRadar(); });
    menu.addItem("Banda 2.4 GHz", "wifi", [] { runBand(); });
#if ENABLE_RADAR_CSI
    menu.addItem("Presenza CSI", "radar", [] { runCsi(); });
#endif
    menu.addSeparator("Strumenti");
    menu.addItem("Sensibilita", "settings", [] { runSensitivity(); });
    menu.addItem("Info radio", "scan", [] { showRadioInfo(); });
    menu.setHint("ESC=indietro  ;.=nav  ENTER=apri");
    menu.run(true);
}

}  

#endif  
