#pragma once






#ifndef ENABLE_MODULE_BLE
#define ENABLE_MODULE_BLE 1
#endif


#ifndef ENABLE_MODULE_CHAT
#define ENABLE_MODULE_CHAT 1
#endif

#ifndef ENABLE_MODULE_WIFI
#define ENABLE_MODULE_WIFI 1
#endif

#ifndef ENABLE_MODULE_IR
#define ENABLE_MODULE_IR 1
#endif

#ifndef ENABLE_MODULE_GAMES
#define ENABLE_MODULE_GAMES 1
#endif



#ifndef ENABLE_HOT_GAMES
#define ENABLE_HOT_GAMES 0
#endif


#define GAMES_ANY (ENABLE_MODULE_GAMES || ENABLE_HOT_GAMES)

#ifndef ENABLE_MODULE_SETTINGS
#define ENABLE_MODULE_SETTINGS 1
#endif

#ifndef ENABLE_MODULE_SD
#define ENABLE_MODULE_SD 1
#endif


#ifndef ENABLE_MODULE_RADAR
#define ENABLE_MODULE_RADAR 1
#endif


#ifndef ENABLE_MODULE_RADIO
#define ENABLE_MODULE_RADIO 1
#endif


#ifndef ENABLE_MODULE_MUSIC
#define ENABLE_MODULE_MUSIC 1
#endif



#ifndef ENABLE_MODULE_BADUSB
#define ENABLE_MODULE_BADUSB 0
#endif


#ifndef ENABLE_MODULE_PCAPTOOLS
#define ENABLE_MODULE_PCAPTOOLS 1
#endif


#ifndef ENABLE_MODULE_BLEEXT
#define ENABLE_MODULE_BLEEXT 1
#endif


#ifndef ENABLE_MODULE_AUDIO
#define ENABLE_MODULE_AUDIO 1
#endif


#ifndef ENABLE_MODULE_BLEHID
#define ENABLE_MODULE_BLEHID 1
#endif


#ifndef ENABLE_MODULE_TOOLS
#define ENABLE_MODULE_TOOLS 1
#endif


#ifndef ENABLE_MODULE_WIFILAB
#define ENABLE_MODULE_WIFILAB 1
#endif


#ifndef ENABLE_MODULE_WPASEC
#define ENABLE_MODULE_WPASEC 1
#endif


#ifndef ENABLE_MODULE_SENSORS
#define ENABLE_MODULE_SENSORS 1
#endif


#ifndef ENABLE_MODULE_WIFIEXT
#define ENABLE_MODULE_WIFIEXT 1
#endif


#ifndef ENABLE_MODULE_ESPNOW
#define ENABLE_MODULE_ESPNOW 1
#endif





#ifndef ENABLE_RADAR_CSI
#define ENABLE_RADAR_CSI 1
#endif



#ifndef ENABLE_OFFENSIVE
#define ENABLE_OFFENSIVE 0
#endif


#ifndef ENABLE_IR_LEARN
#define ENABLE_IR_LEARN 0
#endif


#ifndef IR_TX_PIN
#define IR_TX_PIN 44
#endif

#ifndef SD_CS_PIN
#define SD_CS_PIN 12
#endif
#ifndef SD_MOSI_PIN
#define SD_MOSI_PIN 14
#endif
#ifndef SD_SCK_PIN
#define SD_SCK_PIN 40
#endif
#ifndef SD_MISO_PIN
#define SD_MISO_PIN 39
#endif

namespace fw {
inline constexpr const char* kVersion = "2.3.4";
inline constexpr const char* kTitle = "ORBIT OS v2.3.4";
inline constexpr const char* kShortTitle = "ORBIT OS";
inline constexpr const char* kBuildDate = __DATE__;
}  
