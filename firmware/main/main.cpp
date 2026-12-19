


#include <cstdio>
#include <cerrno>

#include "Display.h"
#include "Home.h"
#include "Navigation.h"
#include "esp_log.h"
#include "esp_heap_caps.h"
#include "nvs_flash.h"
#include "orbit_debug/Console.h"
#include "orbit_hal/display.h"
#include "orbit_mascot/Mascot.h"
#include "orbit_settings/Settings.h"

#if defined(ORBIT_DIAG_CHAT)
#include "orbit_chat/Chat.h"
#endif

#ifdef ORBIT_DIAG_STORE
#include "orbit_store/Store.h"
#include "orbit_wren/GameRuntime.h"
#endif

#ifdef ORBIT_DIAG_NAVI
#include <string>
#include <vector>
#include "orbit_audio/Audio.h"
#include "orbit_store/Store.h"
#include "Navidrome.h"
#endif

static const char *TAG = "orbit";

#ifdef ORBIT_DIAG_SELFTEST
void orbitSelfTest();
#endif

#ifdef ORBIT_DIAG_BITCHAT
#include <cstring>

#include "esp_timer.h"
#include "orbit_bitchat/BitchatImage.h"
#include "orbit_bitchat/BitchatProtocol.h"
#include "orbit_bitchat/BitchatTransport.h"

namespace {
constexpr size_t kDiagSlots = 8;
constexpr size_t kDiagMax = 600;
struct DiagFrame {
    uint16_t len;
    uint8_t data[kDiagMax];
};
DiagFrame g_diag[kDiagSlots];
volatile size_t g_diagHead = 0;
volatile size_t g_diagTail = 0;
volatile size_t g_diagDropped = 0;




void diagRx(const uint8_t* data, size_t len) {
    if (len == 0) {
        return;
    }
    if (orbit_bitchat::imageAcceptWire(data, len)) {
        return;
    }
    if (len > kDiagMax) {
        return;
    }
    const size_t slot = g_diagHead % kDiagSlots;
    g_diag[slot].len = static_cast<uint16_t>(len);
    std::memcpy(g_diag[slot].data, data, len);
    if (g_diagHead - g_diagTail >= kDiagSlots) {
        ++g_diagTail;
        ++g_diagDropped;
    }
    ++g_diagHead;
}
}  


static void bitchatDiag() {
    esp_log_level_set("NimBLE", ESP_LOG_DEBUG);
    orbit_bitchat::Identity identity;
    if (!orbit_bitchat::identityEnsure(&identity)) {
        ESP_LOGE(TAG, "BITCHAT diag: identita' non disponibile");
        return;
    }
    orbit_bitchat::transportSetPeerId(identity.peerId);
    if (!orbit_bitchat::transportStart(diagRx)) {
        ESP_LOGE(TAG, "BITCHAT diag: transport non avviato");
        return;
    }
    ESP_LOGI(TAG, "BITCHAT diag start peer=%02x%02x%02x%02x%02x%02x%02x%02x nick=%s",
             identity.peerId[0], identity.peerId[1], identity.peerId[2], identity.peerId[3],
             identity.peerId[4], identity.peerId[5], identity.peerId[6], identity.peerId[7],
             identity.nickname);
    ESP_LOGI(TAG, "BITCHAT heap free=%u largest=%u",
             static_cast<unsigned>(esp_get_free_heap_size()),
             static_cast<unsigned>(heap_caps_get_largest_free_block(MALLOC_CAP_8BIT)));

    uint8_t packet[512];
    bool sentAnnounce = false;
    bool sentMessage = false;
    uint32_t nextAnnounce = 0;
    uint32_t nextStatus = 0;
    uint16_t fragLastLogged = 0;
    uint16_t imgGot = 0;
    uint16_t imgTotal = 0;
    for (int tick = 0; tick < 60000; ++tick) {  
        orbit_bitchat::imageDrainParked();
        while (g_diagTail != g_diagHead) {
            DiagFrame frame;
            const size_t slot = g_diagTail % kDiagSlots;
            frame = g_diag[slot];
            ++g_diagTail;
            orbit_bitchat::Incoming in;
            if (!orbit_bitchat::parseIncoming(frame.data, frame.len, &in)) {
                ESP_LOGW(TAG,
                         "BITCHAT parse reject v=%u type=%02x ttl=%u flags=%02x len=%u",
                         frame.data[0], frame.data[1], frame.data[2], frame.data[11],
                         static_cast<unsigned>((frame.data[12] << 8) | frame.data[13]));
                continue;
            }
            if (in.isFragment) {
                
                
                orbit_bitchat::imageAcceptFragment(in);
                continue;
            }
            if (in.isAnnounce) {
                ESP_LOGI(TAG,
                         "BITCHAT announce peer=%02x%02x%02x%02x%02x%02x%02x%02x nick=%s ts=%llu",
                         in.senderId[0], in.senderId[1], in.senderId[2], in.senderId[3],
                         in.senderId[4], in.senderId[5], in.senderId[6], in.senderId[7],
                         in.nickname, static_cast<unsigned long long>(in.timestamp));
            } else {
                ESP_LOGI(TAG, "BITCHAT message from=%02x%02x text=\"%s\"", in.senderId[0],
                         in.senderId[1], in.text);
            }
        }

        orbit_bitchat::imageProgress(&imgGot, &imgTotal);
        if (imgGot >= static_cast<uint16_t>(fragLastLogged + 8) ||
            (imgTotal != 0 && imgGot == imgTotal && imgGot != fragLastLogged)) {
            fragLastLogged = imgGot;
            ESP_LOGI(TAG, "BITCHAT frag %u/%u", static_cast<unsigned>(imgGot),
                     static_cast<unsigned>(imgTotal));
        }
        if (const uint8_t lost = orbit_bitchat::imageTakeLost()) {
            ESP_LOGW(TAG, "BITCHAT image lost reason=%u", static_cast<unsigned>(lost));
        }

        if (orbit_bitchat::imageReady()) {
            char path[64] = {};
            
            
            const bool saved = orbit_bitchat::imageSave(path, sizeof(path));
            ESP_LOGI(TAG, "BITCHAT saved=%d path=%s free=%u largest=%u", saved ? 1 : 0, path,
                     static_cast<unsigned>(esp_get_free_heap_size()),
                     static_cast<unsigned>(heap_caps_get_largest_free_block(MALLOC_CAP_8BIT)));
            fragLastLogged = 0;
            if (saved && orbit_bitchat::showJpegFile(path, 20000)) {
                ESP_LOGI(TAG, "BITCHAT shown");
            }
        }

        const uint32_t now = static_cast<uint32_t>(esp_timer_get_time() / 1000);
        const bool synced = orbit_bitchat::clockSynced();
        if (orbit_bitchat::transportHasSubscriber() && synced &&
            static_cast<int32_t>(now - nextAnnounce) >= 0) {
            size_t len = 0;
            if (orbit_bitchat::buildAnnounce(identity, packet, sizeof(packet), &len)) {
                const int rc = orbit_bitchat::transportSend(packet, len);
                ESP_LOGI(TAG, "BITCHAT tx announce len=%u rc=%d", static_cast<unsigned>(len), rc);
                sentAnnounce = true;
                nextAnnounce = now + 5000;
            }
            if (sentAnnounce && !sentMessage) {
                size_t mlen = 0;
                if (orbit_bitchat::buildMessage(identity, "orbit-diag ping", packet,
                                                sizeof(packet), &mlen)) {
                    const int rc = orbit_bitchat::transportSend(packet, mlen);
                    ESP_LOGI(TAG, "BITCHAT tx message len=%u rc=%d",
                             static_cast<unsigned>(mlen), rc);
                    sentMessage = true;
                }
            }
        }
        if (static_cast<int32_t>(now - nextStatus) >= 0) {
            nextStatus = now + 5000;
            ESP_LOGI(TAG, "BITCHAT status peers=%d sub=%d synced=%d drop=%u frag=%u/%u",
                     orbit_bitchat::transportPeerCount(),
                     orbit_bitchat::transportHasSubscriber() ? 1 : 0, synced ? 1 : 0,
                     static_cast<unsigned>(g_diagDropped), static_cast<unsigned>(imgGot),
                     static_cast<unsigned>(imgTotal));
        }
        delay(10);
    }
    orbit_bitchat::transportStop();
    orbit_bitchat::imageReset();
    ESP_LOGI(TAG, "BITCHAT diag end");
}
#endif

#ifdef ORBIT_DIAG_STORE
static void diagStore() {
    ESP_LOGI(TAG, "DIAG store start");
    if (!orbit_store::mountLittleFs()) {
        ESP_LOGE(TAG, "DIAG sd FAILED");
        return;
    }
    const std::vector<std::string> files = orbit_store::installedGames();
    ESP_LOGI(TAG, "DIAG files=%u", static_cast<unsigned>(files.size()));
    for (const std::string& file : files) {
        ESP_LOGI(TAG, "DIAG file %s", file.c_str());
    }
    const std::string probePath = std::string(orbit_store::kGamesDir) + "/2048.wren";
    FILE* probe = std::fopen(probePath.c_str(), "rb");
    ESP_LOGI(TAG, "DIAG fopen=%d errno=%d", probe != nullptr ? 1 : 0, errno);
    if (probe != nullptr) {
        std::fclose(probe);
    }
    std::string error;
    if (!orbit_store::ensureWifi(&error)) {
        ESP_LOGE(TAG, "DIAG wifi FAILED: %s", error.c_str());
        ESP_LOGI(TAG, "DIAG local game");
        const bool localOk = orbit_wren::runGame(std::string(orbit_store::kGamesDir) + "/2048.wren");
        ESP_LOGI(TAG, "DIAG local end ok=%d", localOk ? 1 : 0);
        return;
    }
    std::vector<orbit_store::GameInfo> catalog;
    if (!orbit_store::fetchCatalog(catalog, &error)) {
        ESP_LOGE(TAG, "DIAG catalog FAILED: %s", error.c_str());
        return;
    }
    ESP_LOGI(TAG, "DIAG catalog=%u", static_cast<unsigned>(catalog.size()));
    for (const auto& game : catalog) {
        ESP_LOGI(TAG, "DIAG game %s size=%u installed=%d", game.id.c_str(),
                 static_cast<unsigned>(game.size),
                 orbit_store::gameInstalled(game) ? 1 : 0);
    }
    if (catalog.empty()) {
        return;
    }
    const orbit_store::GameInfo& game = catalog.front();
    
    
    if (!orbit_store::downloadGame(game, &error)) {
        ESP_LOGE(TAG, "DIAG download FAILED: %s", error.c_str());
        return;
    }
    ESP_LOGI(TAG, "DIAG play %s", game.id.c_str());
    const bool ok = orbit_wren::runGame(orbit_store::gamePath(game.id));
    ESP_LOGI(TAG, "DIAG game end ok=%d", ok ? 1 : 0);
}
#endif

#ifdef ORBIT_DIAG_NAVI
static void diagNaviHeap(const char* step) {
    ESP_LOGI(TAG, "DIAG navi heap %s free=%u largest=%u", step,
             static_cast<unsigned>(esp_get_free_heap_size()),
             static_cast<unsigned>(heap_caps_get_largest_free_block(MALLOC_CAP_8BIT)));
}

static void diagNaviCredsFile() {
    const char* path = "/sd/data/creds/navidrome";
    FILE* file = std::fopen(path, "rb");
    ESP_LOGI(TAG, "DIAG navi creds file=%d errno=%d", file != nullptr ? 1 : 0, errno);
    if (file == nullptr) {
        return;
    }
    char line[192];
    while (std::fgets(line, sizeof(line), file) != nullptr) {
        std::string text(line);
        while (!text.empty() && (text.back() == '\n' || text.back() == '\r')) {
            text.pop_back();
        }
        const size_t eq = text.find('=');
        if (eq == std::string::npos) {
            continue;
        }
        const std::string key = text.substr(0, eq);
        const std::string value = text.substr(eq + 1);
        if (key == "pass") {
            ESP_LOGI(TAG, "DIAG navi creds passLen=%u",
                     static_cast<unsigned>(value.size()));
        } else {
            ESP_LOGI(TAG, "DIAG navi creds %s=%s", key.c_str(), value.c_str());
        }
    }
    std::fclose(file);
}

static void diagNavi() {
    ESP_LOGI(TAG, "DIAG navi start");
    diagNaviHeap("start");

    const bool sdMounted = orbit_store::mountSd();
    ESP_LOGI(TAG, "DIAG navi sd=%d", sdMounted ? 1 : 0);
    diagNaviHeap("sd");
    diagNaviCredsFile();

    const std::string beforeUrl = orbit_settings::navidromeUrl();
    const std::string beforeUser = orbit_settings::navidromeUser();
    const std::string beforePass = orbit_settings::navidromePassword();
    ESP_LOGI(TAG, "DIAG navi cfg before url=%s user=%s configured=%d passLen=%u",
             beforeUrl.c_str(), beforeUser.c_str(),
             orbit_settings::navidromeConfigured() ? 1 : 0,
             static_cast<unsigned>(beforePass.size()));

    const bool saved = orbit_settings::setNavidrome("http://192.168.1.20:4533",
                                                    "lore_121", "lorenzo11");
    ESP_LOGI(TAG, "DIAG navi set=%d", saved ? 1 : 0);
    const std::string afterUrl = orbit_settings::navidromeUrl();
    const std::string afterUser = orbit_settings::navidromeUser();
    const std::string afterPass = orbit_settings::navidromePassword();
    ESP_LOGI(TAG, "DIAG navi cfg after url=%s user=%s configured=%d passLen=%u",
             afterUrl.c_str(), afterUser.c_str(),
             orbit_settings::navidromeConfigured() ? 1 : 0,
             static_cast<unsigned>(afterPass.size()));
    diagNaviCredsFile();

    std::string error;
    const bool wifiOk = orbit_store::ensureWifi(&error);
    ESP_LOGI(TAG, "DIAG navi wifi=%d err=%s", wifiOk ? 1 : 0, error.c_str());
    diagNaviHeap("wifi");

    error.clear();
    const bool pingOk = orbit_audio::navidromePing(&error);
    ESP_LOGI(TAG, "DIAG navi ping=%d err=%s", pingOk ? 1 : 0, error.c_str());
    diagNaviHeap("ping");

    std::vector<orbit_audio::NdAlbum> albums;
    error.clear();
    const bool albumsOk = orbit_audio::navidromeAlbums(albums, &error);
    ESP_LOGI(TAG, "DIAG navi albums=%d count=%u err=%s", albumsOk ? 1 : 0,
             static_cast<unsigned>(albums.size()), error.c_str());
    if (!albums.empty()) {
        const orbit_audio::NdAlbum& album = albums.front();
        ESP_LOGI(TAG, "DIAG navi album0 id=%s name=%s artist=%s songCount=%d",
                 album.id.c_str(), album.name.c_str(), album.artist.c_str(),
                 album.songCount);
    }
    diagNaviHeap("albums");

    std::vector<orbit_audio::NdSong> songs;
    if (!albums.empty()) {
        error.clear();
        const bool songsOk =
            orbit_audio::navidromeAlbumSongs(albums.front().id, songs, &error);
        ESP_LOGI(TAG, "DIAG navi songs=%d count=%u err=%s", songsOk ? 1 : 0,
                 static_cast<unsigned>(songs.size()), error.c_str());
        if (!songs.empty()) {
            const orbit_audio::NdSong& song = songs.front();
            ESP_LOGI(TAG, "DIAG navi song0 id=%s title=%s suffix=%s duration=%d",
                     song.id.c_str(), song.title.c_str(), song.suffix.c_str(),
                     song.duration);
        }
        diagNaviHeap("songs");
    }

    if (!songs.empty()) {
        const char* dest = "/sd/navidrome.mp3";
        error.clear();
        const bool dlOk = orbit_audio::navidromeDownload(
            songs.front().id, songs.front().suffix, dest,
            [](size_t done, size_t total) {
                ESP_LOGI(TAG, "DIAG navi dl %u/%u", static_cast<unsigned>(done),
                         static_cast<unsigned>(total));
            },
            &error);
        long fileSize = -1;
        FILE* file = std::fopen(dest, "rb");
        if (file != nullptr) {
            std::fseek(file, 0, SEEK_END);
            fileSize = std::ftell(file);
            std::fclose(file);
        }
        ESP_LOGI(TAG, "DIAG navi download=%d err=%s size=%ld", dlOk ? 1 : 0,
                 error.c_str(), fileSize);
        diagNaviHeap("download");
    }

    ESP_LOGI(TAG, "DIAG navi end");
    for (;;) {
        delay(5000);
        diagNaviHeap("alive");
    }
}
#endif

extern "C" void app_main(void) {
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        
        ESP_LOGW(TAG, "NVS non inizializzabile (%s): riapro senza erase",
                 esp_err_to_name(err));
    } else if (err != ESP_OK) {
        ESP_LOGE(TAG, "nvs_flash_init: %s", esp_err_to_name(err));
    }

    ESP_LOGI(TAG, "OrbitOS 3.0 IDF boot");
    navigation::begin();
    orbit_settings::begin();
    mascot::begin();

    const uint8_t savedRotation = orbit_settings::rotation();
    if (!display::begin(savedRotation)) {
        ESP_LOGE(TAG, "framebuffer non disponibile: disegno diretto");
    }
    if (display::rotation() != savedRotation) {
        display::applyRotation(savedRotation);
        if (display::rotation() != savedRotation) {
            orbit_settings::setRotation(display::rotation());
        }
    }
    display::setTheme(orbit_settings::theme());
    orbit_hal::displayBrightness(orbit_settings::brightness());
    display::splash();
    orbit_debug::begin();
#ifdef ORBIT_DIAG_SELFTEST
    orbitSelfTest();
#endif
#ifdef ORBIT_DIAG_BITCHAT
    bitchatDiag();
#endif

    ESP_LOGI(TAG, "Home");
#if defined(ORBIT_DIAG_CHAT)
    orbit_chat::runMenu();
#elif defined(ORBIT_DIAG_STORE)
    diagStore();
#elif defined(ORBIT_DIAG_NAVI)
    diagNavi();
#else
    orbit_app::runHome();
#endif
}
