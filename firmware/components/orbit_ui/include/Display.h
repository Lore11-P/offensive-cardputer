#pragma once

#include "orbit_compat.h"
#include <stdint.h>
#include <string>
#include <vector>

#include "OrbitPalette.h"






namespace display {


enum Tok : uint8_t {
    T_bg,
    T_bg2,
    T_bg3,
    T_line,
    T_line2,
    T_dim,
    T_text,
    T_hi,
    T_acc,
    T_accD,
    T_accL,
    T_sec,
    T_secD,
    T_onAcc,
    T_ok,
    T_warn,
    T_err,
    T_sky0,
    T_sky1,
    T_sky2,
    T_pl0,
    T_pl1,
    T_pl2,
    T_pl3,
    T_pl4,
    T_atm,
    T_city,
    T_star,
    T_accM,
    T_secM,
    T_lineM,
    T_textM,
    T_black,
    T_gold,
    T_goldD,
    T_goldL,
    T_flame0,
    T_flame1,
    T_flame2,
    T_flame3,
    T_ink,
    T_secL,
    T_errD,
    T_errL,
    T_okL,
    T_okD,
    T_COUNT
};

extern uint16_t pal[orbit_palette::kTokenCount];
inline uint16_t C(Tok t) { return pal[t]; }



extern uint16_t kBlack;
extern uint16_t kWhite;
extern uint16_t kBackground;
extern uint16_t kPanel;
extern uint16_t kHeader;
extern uint16_t kAccent;
extern uint16_t kAccentDark;
extern uint16_t kText;
extern uint16_t kTextDim;
extern uint16_t kWarning;
extern uint16_t kDanger;
extern uint16_t kInfo;
extern uint16_t kPaper;
extern uint16_t kPaperLight;
extern uint16_t kInk;
extern uint16_t kMuted;
extern uint16_t kNeoYellow;
extern uint16_t kNeoCyan;
extern uint16_t kNeoPink;
extern uint16_t kNeoGreen;
extern uint16_t kNeoOrange;
extern uint16_t kNeoRed;

constexpr uint8_t kThemeCount = orbit_palette::kThemeCount;
void setTheme(uint8_t id);
uint8_t themeId();
const char* themeName(uint8_t id);
const char* themeNote(uint8_t id);

uint16_t themeColor(uint8_t id, Tok token);



bool begin(uint8_t rotation = 0);


void applyRotation(uint8_t index);

uint8_t rotation();


lgfx::LGFXBase& g();

int width();
int height();


bool framebufferActive();

uint32_t framebufferBytes();

uint8_t framebufferBpp();
bool framebufferFallback();


bool releaseFramebuffer();
bool restoreFramebuffer();

void clear(uint16_t color = kBackground);
void push();


void push(int x, int y, int w, int h);



void text(int x, int y, const std::string& s, uint16_t color, uint8_t font = 2);
void text(int x, int y, const char* s, uint16_t color, uint8_t font = 2);
void textCentered(int y, const std::string& s, uint16_t color, uint8_t font = 2);
void textCentered(int y, const char* s, uint16_t color, uint8_t font = 2);
void wrapText(int x, int y, int maxWidth, const std::vector<std::string>& lines, uint16_t color,
              uint8_t font = 2, int lineHeight = 12);
int textWidth(const std::string& s, uint8_t font = 2);
int textWidth(const char* s, uint8_t font = 2);
int textHeight(uint8_t font = 2);


void header(const std::string& title, const std::string& parent = "");



bool chargingLikely();
void resetChargingDetector();



void footer(const std::string& hint, const std::string& trailing = "");


void footerTick();



uint16_t batterySignature();



void drawIcon(const std::string& icon, int x, int y, int size);

bool drawOrbitIcon(const std::string& icon, int x, int y, int size, uint16_t tint = 0);


void splash();


void led(bool on, int x, int y, uint16_t color = kDanger);

void progressBar(int x, int y, int w, int h, float fraction, uint16_t color = kAccent);

void progressRing(int cx, int cy, int radius, float fraction, uint16_t color = kAccent);

void trajectory(int x, int y, int w, int h, float fraction, const std::string& label = "");


bool saveScreenshot(const std::string& path);

}  
