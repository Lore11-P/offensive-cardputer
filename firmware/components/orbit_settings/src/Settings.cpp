#include "orbit_settings/Settings.h"

#include <cctype>
#include <cerrno>
#include <cstdio>
#include <string>

#include <esp_log.h>
#include <nvs.h>
#include <sys/stat.h>

#include "orbit_store/Store.h"

namespace orbit_settings {
namespace {

constexpr const char* kTag = "settings";
constexpr const char* kNamespace = "orbit-cfg";
constexpr const char* kCredsDir = "/sd/data/creds";
constexpr const char* kCredsPath = "/sd/data/creds/navidrome";
constexpr const char* kCredsTmpPath = "/sd/data/creds/navidrome.tmp";
constexpr uint8_t kDefaultBrightness = 128;
constexpr uint8_t kDefaultTheme = 0;
constexpr uint8_t kDefaultRotation = 0;  
constexpr const char* kDefaultNickname = "ORBIT";

uint8_t s_brightness = kDefaultBrightness;
uint8_t s_theme = kDefaultTheme;
uint8_t s_rotation = kDefaultRotation;
std::string s_nickname = kDefaultNickname;
std::string s_navidromeUrl;
std::string s_navidromeUser;
std::string s_navidromePassword;
bool s_sdLoaded = false;

std::string cleanText(const std::string& value, size_t maxLen) {
    std::string out;
    out.reserve(value.size());
    for (char c : value) {
        if (c >= 0x20 && c < 0x7F && out.size() < maxLen) {
            out.push_back(c);
        }
    }
    while (!out.empty() && out.back() == ' ') {
        out.pop_back();
    }
    return out;
}

std::string normalizeUrl(const std::string& url) {
    std::string cleanUrl = cleanText(url, 120);
    if (!cleanUrl.empty() && cleanUrl.find("://") == std::string::npos) {
        cleanUrl = "http://" + cleanUrl;
    }
    while (!cleanUrl.empty() && cleanUrl.back() == '/') {
        cleanUrl.pop_back();
    }
    return cleanUrl;
}

void applyCredsLine(const std::string& line, std::string& url, std::string& user,
                    std::string& pass) {
    const size_t eq = line.find('=');
    if (eq == std::string::npos) {
        return;
    }
    std::string key = line.substr(0, eq);
    if (key.size() >= 3 && key.compare(0, 3, "\xEF\xBB\xBF") == 0) {
        key.erase(0, 3);
    }
    std::string value = line.substr(eq + 1);
    while (!value.empty() && (value.back() == '\r' || value.back() == '\n')) {
        value.pop_back();
    }
    if (key == "url") {
        url = normalizeUrl(value);
    } else if (key == "user") {
        user = cleanText(value, 47);
    } else if (key == "pass") {
        pass = cleanText(value, 95);
    }
}

bool ensureCredsDir() {
    if (mkdir("/sd/data", 0755) != 0 && errno != EEXIST) {
        return false;
    }
    if (mkdir(kCredsDir, 0755) != 0 && errno != EEXIST) {
        return false;
    }
    return true;
}

bool writeNavidromeFile() {
    if (!orbit_store::mountSd() || !ensureCredsDir()) {
        return false;
    }
    const std::string content = "url=" + s_navidromeUrl + "\nuser=" + s_navidromeUser +
                                "\npass=" + s_navidromePassword + "\n";
    FILE* file = std::fopen(kCredsTmpPath, "wb");
    if (file != nullptr) {
        const bool written = std::fwrite(content.data(), 1, content.size(), file) == content.size();
        const bool closed = std::fclose(file) == 0;
        if (written && closed && std::rename(kCredsTmpPath, kCredsPath) == 0) {
            return true;
        }
        std::remove(kCredsTmpPath);
    }
    file = std::fopen(kCredsPath, "wb");
    if (file == nullptr) {
        return false;
    }
    const bool written = std::fwrite(content.data(), 1, content.size(), file) == content.size();
    const bool closed = std::fclose(file) == 0;
    return written && closed;
}

bool removeNavidromeFile() {
    if (!orbit_store::mountSd()) {
        return false;
    }
    return std::remove(kCredsPath) == 0 || errno == ENOENT;
}

bool loadNavidromeFromSd() {
    if (!orbit_store::mountSd()) {
        return false;
    }
    ensureCredsDir();
    FILE* file = std::fopen(kCredsPath, "rb");
    if (file == nullptr) {
        if (errno == ENOENT && !s_navidromeUrl.empty() && !s_navidromeUser.empty()) {
            writeNavidromeFile();
        }
        return true;
    }
    std::string url;
    std::string user;
    std::string pass;
    char line[192];
    while (std::fgets(line, sizeof(line), file) != nullptr) {
        applyCredsLine(line, url, user, pass);
    }
    std::fclose(file);
    if (!url.empty() || !user.empty()) {
        s_navidromeUrl = url;
        s_navidromeUser = user;
        s_navidromePassword = pass;
    }
    return true;
}

void ensureNavidromeLoaded() {
    if (s_sdLoaded) {
        return;
    }
    if (loadNavidromeFromSd()) {
        s_sdLoaded = true;
    }
}

void save() {
    nvs_handle_t handle = 0;
    if (nvs_open(kNamespace, NVS_READWRITE, &handle) != ESP_OK) {
        ESP_LOGW(kTag, "NVS non disponibile");
        return;
    }
    nvs_set_u8(handle, "bright", s_brightness);
    nvs_set_u8(handle, "theme", s_theme);
    nvs_set_u8(handle, "rot", s_rotation);
    nvs_set_str(handle, "nick", s_nickname.c_str());
    nvs_set_str(handle, "nd_url", s_navidromeUrl.c_str());
    nvs_set_str(handle, "nd_user", s_navidromeUser.c_str());
    nvs_set_str(handle, "nd_pass", s_navidromePassword.c_str());
    nvs_commit(handle);
    nvs_close(handle);
}

}  

void begin() {
    
    nvs_handle_t handle = 0;
    if (nvs_open(kNamespace, NVS_READONLY, &handle) == ESP_OK) {
        uint8_t value = 0;
        if (nvs_get_u8(handle, "bright", &value) == ESP_OK) {
            s_brightness = value;
        }
        if (nvs_get_u8(handle, "theme", &value) == ESP_OK && value < 16) {
            s_theme = value;
        }
        if (nvs_get_u8(handle, "rot", &value) == ESP_OK && value < 4) {
            s_rotation = value;
        }
        char nick[16] = {};
        size_t nickLen = sizeof(nick);
        if (nvs_get_str(handle, "nick", nick, &nickLen) == ESP_OK && nick[0] != '\0') {
            s_nickname = nick;
        }
        char url[128] = {};
        size_t urlLen = sizeof(url);
        if (nvs_get_str(handle, "nd_url", url, &urlLen) == ESP_OK) {
            s_navidromeUrl = url;
        }
        char user[48] = {};
        size_t userLen = sizeof(user);
        if (nvs_get_str(handle, "nd_user", user, &userLen) == ESP_OK) {
            s_navidromeUser = user;
        }
        char pass[96] = {};
        size_t passLen = sizeof(pass);
        if (nvs_get_str(handle, "nd_pass", pass, &passLen) == ESP_OK) {
            s_navidromePassword = pass;
        }
        nvs_close(handle);
        return;
    }

    
    nvs_handle_t legacy = 0;
    if (nvs_open("cardputer-fw", NVS_READONLY, &legacy) != ESP_OK) {
        return;
    }
    uint32_t magic = 0;
    if (nvs_get_u32(legacy, "magic", &magic) == ESP_OK && magic == 0x43504631) {
        uint8_t value = 0;
        if (nvs_get_u8(legacy, "bright", &value) == ESP_OK) {
            s_brightness = value;
        }
        if (nvs_get_u8(legacy, "theme", &value) == ESP_OK && value < 16) {
            s_theme = value;
        }
        if (nvs_get_u8(legacy, "rot", &value) == ESP_OK && value < 4) {
            s_rotation = value;
        }
        char nick[16] = {};
        size_t nickLen = sizeof(nick);
        if (nvs_get_str(legacy, "chat_nick", nick, &nickLen) == ESP_OK && nick[0] != '\0') {
            s_nickname = nick;
        }
        ESP_LOGI(kTag, "impostazioni importate dal firmware 2.x");
        save();
    }
    nvs_close(legacy);
}

uint8_t brightness() {
    return s_brightness;
}

uint8_t theme() {
    return s_theme;
}

uint8_t rotation() {
    return s_rotation;
}

std::string nickname() {
    return s_nickname;
}

void setBrightness(uint8_t value) {
    s_brightness = value;
    save();
}

void setTheme(uint8_t id) {
    if (id >= 16) {
        return;
    }
    s_theme = id;
    save();
}

void setRotation(uint8_t index) {
    if (index >= 4) {
        return;
    }
    s_rotation = index;
    save();
}

void setNickname(const std::string& value) {
    std::string clean;
    for (char c : value) {
        if (c >= 0x20 && c < 0x7F && clean.size() < 6) {
            clean.push_back(c);
        }
    }
    while (!clean.empty() && clean.back() == ' ') {
        clean.pop_back();
    }
    if (clean.empty()) {
        return;
    }
    s_nickname = clean;
    save();
}

std::string navidromeUrl() {
    ensureNavidromeLoaded();
    return s_navidromeUrl;
}

std::string navidromeUser() {
    ensureNavidromeLoaded();
    return s_navidromeUser;
}

std::string navidromePassword() {
    ensureNavidromeLoaded();
    return s_navidromePassword;
}

bool navidromeConfigured() {
    ensureNavidromeLoaded();
    return !s_navidromeUrl.empty() && !s_navidromeUser.empty();
}

bool setNavidrome(const std::string& url, const std::string& user,
                  const std::string& password) {
    s_sdLoaded = true;
    s_navidromeUrl = normalizeUrl(url);
    s_navidromeUser = cleanText(user, 47);
    s_navidromePassword = cleanText(password, 95);
    save();
    if (s_navidromeUrl.empty()) {
        return removeNavidromeFile();
    }
    return writeNavidromeFile();
}

}  
