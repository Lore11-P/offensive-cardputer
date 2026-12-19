#include "Navidrome.h"

#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include <esp_crt_bundle.h>
#include <esp_heap_caps.h>
#include <esp_http_client.h>
#include <esp_log.h>
#include <esp_random.h>
#include <mbedtls/md.h>

#include "SubsonicJson.h"
#include "orbit_bitchat/JpegToRgb332.h"
#include "orbit_settings/Settings.h"

namespace orbit_audio {
namespace {

constexpr const char* kTag = "navidrome";
constexpr const char* kClient = "OrbitOS";
constexpr const char* kApiVersion = "1.16.1";
constexpr size_t kMaxJsonBytes = 28 * 1024;
constexpr size_t kProgressStep = 64 * 1024;

char s_body[kMaxJsonBytes + 1];
size_t s_bodyLen = 0;

void setError(std::string* error, const std::string& text) {
    if (error != nullptr) {
        *error = text;
    }
}

std::string hexString(const uint8_t* data, size_t len) {
    constexpr char kDigits[] = "0123456789abcdef";
    std::string out;
    out.reserve(len * 2);
    for (size_t i = 0; i < len; ++i) {
        out.push_back(kDigits[data[i] >> 4]);
        out.push_back(kDigits[data[i] & 0x0F]);
    }
    return out;
}

std::string md5Hex(const std::string& data) {
    const mbedtls_md_info_t* info = mbedtls_md_info_from_type(MBEDTLS_MD_MD5);
    uint8_t digest[16] = {};
    if (info == nullptr ||
        mbedtls_md(info, reinterpret_cast<const uint8_t*>(data.data()), data.size(),
                   digest) != 0) {
        ESP_LOGE(kTag, "md5 fail info=%d", info != nullptr ? 1 : 0);
        return std::string();
    }
    return hexString(digest, sizeof(digest));
}

std::string maskUrl(const std::string& url) {
    const size_t tokenAt = url.find("&t=");
    const size_t saltAt =
        tokenAt == std::string::npos ? std::string::npos : url.find("&s=", tokenAt + 3);
    if (tokenAt == std::string::npos || saltAt == std::string::npos) {
        return url;
    }
    return url.substr(0, tokenAt + 3) + "<" +
           std::to_string(saltAt - tokenAt - 3) + ">" + url.substr(saltAt);
}

std::string urlEncode(const std::string& text) {
    constexpr char kDigits[] = "0123456789ABCDEF";
    std::string out;
    out.reserve(text.size() * 3);
    for (unsigned char c : text) {
        const bool plain = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
                           (c >= '0' && c <= '9') || c == '-' || c == '_' ||
                           c == '.' || c == '~';
        if (plain) {
            out.push_back(static_cast<char>(c));
        } else {
            out.push_back('%');
            out.push_back(kDigits[c >> 4]);
            out.push_back(kDigits[c & 0x0F]);
        }
    }
    return out;
}

std::string authQuery() {
    char salt[17];
    std::snprintf(salt, sizeof(salt), "%08lx",
                  static_cast<unsigned long>(esp_random()));
    const std::string pass = orbit_settings::navidromePassword();
    const std::string token = md5Hex(pass + salt);
    ESP_LOGI(kTag, "auth user=%s passLen=%u salt=%s tokenLen=%u",
             orbit_settings::navidromeUser().c_str(), static_cast<unsigned>(pass.size()),
             salt, static_cast<unsigned>(token.size()));
    std::string query = "u=" + urlEncode(orbit_settings::navidromeUser());
    query += "&t=" + token;
    query += "&s=" + std::string(salt);
    query += "&v=" + std::string(kApiVersion);
    query += "&c=" + std::string(kClient);
    query += "&f=json";
    return query;
}

std::string endpoint(const char* method, const std::string& extra, bool json = true) {
    std::string auth = authQuery();
    if (!json) {
        const size_t at = auth.find("&f=json");
        if (at != std::string::npos) {
            auth.erase(at, 7);
        }
    }
    std::string url = orbit_settings::navidromeUrl() + "/rest/" + method + ".view?";
    url += auth;
    if (!extra.empty()) {
        url += "&";
        url += extra;
    }
    return url;
}

bool httpGetText(const std::string& url, std::string* error) {
    ESP_LOGI(kTag, "GET %s", maskUrl(url).c_str());
    ESP_LOGI(kTag, "GET heap free=%u largest=%u",
             static_cast<unsigned>(esp_get_free_heap_size()),
             static_cast<unsigned>(heap_caps_get_largest_free_block(MALLOC_CAP_8BIT)));
    s_bodyLen = 0;
    esp_http_client_config_t config = {};
    config.url = url.c_str();
    config.timeout_ms = 15000;
    config.buffer_size = 2048;
    config.crt_bundle_attach = esp_crt_bundle_attach;
    config.disable_auto_redirect = true;
    esp_http_client_handle_t client = esp_http_client_init(&config);
    if (client == nullptr) {
        ESP_LOGE(kTag, "GET init failed");
        setError(error, "Client HTTP non disponibile.");
        return false;
    }
    esp_http_client_set_header(client, "User-Agent", kClient);

    bool ok = false;
    do {
        const esp_err_t openErr = esp_http_client_open(client, 0);
        if (openErr != ESP_OK) {
            ESP_LOGE(kTag, "GET open err=%s", esp_err_to_name(openErr));
            setError(error, "Server non raggiungibile.");
            break;
        }
        const int64_t headers = esp_http_client_fetch_headers(client);
        const int status = esp_http_client_get_status_code(client);
        ESP_LOGI(kTag, "GET status=%d headers=%ld contentLen=%lld", status,
                 static_cast<long>(headers),
                 static_cast<long long>(esp_http_client_get_content_length(client)));
        if (headers < 0) {
            ESP_LOGE(kTag, "GET headers err=%ld", static_cast<long>(headers));
            setError(error, "Server non raggiungibile.");
            break;
        }
        if (status != 200) {
            ESP_LOGW(kTag, "GET HTTP %d", status);
            setError(error, "HTTP " + std::to_string(status));
            break;
        }
        if (headers > static_cast<int64_t>(kMaxJsonBytes)) {
            ESP_LOGW(kTag, "GET too large headers=%ld", static_cast<long>(headers));
            setError(error, "Risposta troppo grande.");
            break;
        }
        char buffer[512];
        for (;;) {
            const int read = esp_http_client_read(client, buffer, sizeof(buffer));
            if (read < 0) {
                ESP_LOGE(kTag, "GET read err=%d", read);
                setError(error, "Lettura interrotta.");
                break;
            }
            if (read == 0) {
                if (!esp_http_client_is_complete_data_received(client)) {
                    ESP_LOGW(kTag, "GET incomplete bytes=%u", static_cast<unsigned>(s_bodyLen));
                    setError(error, "Lettura interrotta.");
                    break;
                }
                ESP_LOGI(kTag, "GET eof bytes=%u", static_cast<unsigned>(s_bodyLen));
                ok = true;
                break;
            }
            if (s_bodyLen + static_cast<size_t>(read) > kMaxJsonBytes) {
                ESP_LOGW(kTag, "GET too large bytes=%u", static_cast<unsigned>(s_bodyLen));
                setError(error, "Risposta troppo grande.");
                break;
            }
            std::memcpy(s_body + s_bodyLen, buffer, static_cast<size_t>(read));
            s_bodyLen += static_cast<size_t>(read);
        }
    } while (false);

    esp_http_client_close(client);
    esp_http_client_cleanup(client);
    if (!ok) {
        s_bodyLen = 0;
    }
    return ok;
}

}  

bool navidromeConfigured() {
    return !orbit_settings::navidromeUrl().empty() &&
           !orbit_settings::navidromeUser().empty();
}

bool navidromePing(std::string* error) {
    if (!navidromeConfigured()) {
        setError(error, "Navidrome non configurato.");
        return false;
    }
    if (!httpGetText(endpoint("ping", ""), error)) {
        return false;
    }
    return subsonic::parsePing(s_body, s_bodyLen, error);
}

bool navidromeAlbums(std::vector<NdAlbum>& out, std::string* error) {
    if (!navidromeConfigured()) {
        setError(error, "Navidrome non configurato.");
        return false;
    }
    const std::string query = "type=alphabeticalByName&size=" +
                              std::to_string(subsonic::kMaxAlbums) + "&offset=0";
    if (!httpGetText(endpoint("getAlbumList2", query), error)) {
        return false;
    }
    return subsonic::parseAlbums(s_body, s_bodyLen, out, error);
}

bool navidromeAlbumSongs(const std::string& albumId, std::vector<NdSong>& out,
                         std::string* error) {
    if (!navidromeConfigured()) {
        setError(error, "Navidrome non configurato.");
        return false;
    }
    if (!httpGetText(endpoint("getAlbum", "id=" + urlEncode(albumId)), error)) {
        return false;
    }
    return subsonic::parseAlbumSongs(s_body, s_bodyLen, out, error);
}
bool navidromeDownload(const std::string& songId, const std::string& suffix,
                       const std::string& destPath,
                       const std::function<void(size_t, size_t)>& progress,
                       std::string* error) {
    if (!navidromeConfigured()) {
        setError(error, "Navidrome non configurato.");
        return false;
    }
    std::string extra = "id=" + urlEncode(songId);
    std::string suffixLower = suffix;
    for (char& c : suffixLower) {
        if (c >= 'A' && c <= 'Z') {
            c = static_cast<char>(c - 'A' + 'a');
        }
    }
    if (suffixLower != "mp3") {
        extra += "&format=mp3";
    }

    esp_http_client_config_t config = {};
    const std::string url = endpoint("stream", extra, false);
    ESP_LOGI(kTag, "STREAM %s", maskUrl(url).c_str());
    config.url = url.c_str();
    config.timeout_ms = 30000;
    config.buffer_size = 2048;
    config.crt_bundle_attach = esp_crt_bundle_attach;
    config.disable_auto_redirect = true;
    esp_http_client_handle_t client = esp_http_client_init(&config);
    if (client == nullptr) {
        ESP_LOGE(kTag, "STREAM init failed");
        setError(error, "Client HTTP non disponibile.");
        return false;
    }
    esp_http_client_set_header(client, "User-Agent", kClient);

    FILE* file = nullptr;
    bool ok = false;
    do {
        const esp_err_t openErr = esp_http_client_open(client, 0);
        if (openErr != ESP_OK) {
            ESP_LOGE(kTag, "STREAM open err=%s", esp_err_to_name(openErr));
            setError(error, "Server non raggiungibile.");
            break;
        }
        const int64_t headers = esp_http_client_fetch_headers(client);
        const int status = esp_http_client_get_status_code(client);
        const int64_t contentLength = esp_http_client_get_content_length(client);
        ESP_LOGI(kTag, "STREAM status=%d headers=%ld contentLen=%lld", status,
                 static_cast<long>(headers), static_cast<long long>(contentLength));
        if (headers < 0) {
            ESP_LOGE(kTag, "STREAM headers err=%ld", static_cast<long>(headers));
            setError(error, "Server non raggiungibile.");
            break;
        }
        if (status != 200) {
            ESP_LOGW(kTag, "STREAM HTTP %d", status);
            setError(error, "HTTP " + std::to_string(status));
            break;
        }
        const size_t total = contentLength > 0 ? static_cast<size_t>(contentLength) : 0;
        file = std::fopen(destPath.c_str(), "wb");
        if (file == nullptr) {
            ESP_LOGE(kTag, "STREAM fopen failed errno=%d", errno);
            setError(error, "microSD non scrivibile.");
            break;
        }
        char buffer[2048];
        size_t done = 0;
        size_t reported = 0;
        bool readOk = false;
        for (;;) {
            const int read = esp_http_client_read(client, buffer, sizeof(buffer));
            if (read < 0) {
                ESP_LOGE(kTag, "STREAM read err=%d done=%u", read,
                         static_cast<unsigned>(done));
                setError(error, "Download interrotto.");
                break;
            }
            if (read == 0) {
                if (!esp_http_client_is_complete_data_received(client)) {
                    ESP_LOGW(kTag, "STREAM incomplete done=%u", static_cast<unsigned>(done));
                    setError(error, "Download interrotto.");
                    break;
                }
                readOk = true;
                break;
            }
            if (done == 0) {
                const unsigned char* head = reinterpret_cast<const unsigned char*>(buffer);
                const bool id3 = read >= 3 && head[0] == 'I' && head[1] == 'D' && head[2] == '3';
                const bool frame = read >= 2 && head[0] == 0xFF && (head[1] & 0xE0) == 0xE0;
                if (!id3 && !frame) {
                    ESP_LOGW(kTag, "STREAM not mp3 first=%02x %02x", head[0],
                             read >= 2 ? head[1] : 0);
                    setError(error, "Brano non disponibile.");
                    break;
                }
            }
            if (std::fwrite(buffer, 1, static_cast<size_t>(read), file) !=
                static_cast<size_t>(read)) {
                ESP_LOGE(kTag, "STREAM fwrite failed errno=%d done=%u", errno,
                         static_cast<unsigned>(done));
                setError(error, "Scrittura su microSD fallita.");
                break;
            }
            done += static_cast<size_t>(read);
            if (progress && done - reported >= kProgressStep) {
                reported = done;
                progress(done, total);
            }
        }
        ESP_LOGI(kTag, "STREAM eof readOk=%d done=%u total=%u", readOk ? 1 : 0,
                 static_cast<unsigned>(done), static_cast<unsigned>(total));
        if (readOk && done == 0) {
            setError(error, "Stream vuoto.");
        } else if (readOk) {
            ok = true;
            if (progress) {
                progress(done, total);
            }
        }
    } while (false);

    if (file != nullptr) {
        std::fclose(file);
    }
    esp_http_client_close(client);
    esp_http_client_cleanup(client);
    if (!ok) {
        std::remove(destPath.c_str());
    } else {
        ESP_LOGI(kTag, "scarico %s completato", destPath.c_str());
    }
    return ok;
}

NdStream::NdStream() = default;

NdStream::~NdStream() {
    close();
}

bool NdStream::open(const std::string& songId, const std::string& suffix,
                    std::string* error) {
    close();
    if (!navidromeConfigured()) {
        setError(error, "Navidrome non configurato.");
        return false;
    }
    std::string extra = "id=" + urlEncode(songId);
    std::string suffixLower = suffix;
    for (char& c : suffixLower) {
        if (c >= 'A' && c <= 'Z') {
            c = static_cast<char>(c - 'A' + 'a');
        }
    }
    if (suffixLower != "mp3") {
        extra += "&format=mp3";
    }

    esp_http_client_config_t config = {};
    const std::string url = endpoint("stream", extra, false);
    ESP_LOGI(kTag, "STREAM %s", maskUrl(url).c_str());
    config.url = url.c_str();
    config.timeout_ms = 10000;
    config.buffer_size = 2048;
    config.crt_bundle_attach = esp_crt_bundle_attach;
    config.disable_auto_redirect = true;
    esp_http_client_handle_t client = esp_http_client_init(&config);
    if (client == nullptr) {
        ESP_LOGE(kTag, "STREAM init failed");
        setError(error, "Client HTTP non disponibile.");
        return false;
    }
    esp_http_client_set_header(client, "User-Agent", kClient);

    bool ok = false;
    do {
        const esp_err_t openErr = esp_http_client_open(client, 0);
        if (openErr != ESP_OK) {
            ESP_LOGE(kTag, "STREAM open err=%s", esp_err_to_name(openErr));
            setError(error, "Server non raggiungibile.");
            break;
        }
        const int64_t headers = esp_http_client_fetch_headers(client);
        const int status = esp_http_client_get_status_code(client);
        ESP_LOGI(kTag, "STREAM status=%d headers=%ld contentLen=%lld", status,
                 static_cast<long>(headers),
                 static_cast<long long>(esp_http_client_get_content_length(client)));
        if (headers < 0) {
            ESP_LOGE(kTag, "STREAM headers err=%ld", static_cast<long>(headers));
            setError(error, "Server non raggiungibile.");
            break;
        }
        if (status != 200) {
            ESP_LOGW(kTag, "STREAM HTTP %d", status);
            setError(error, "HTTP " + std::to_string(status));
            break;
        }
        ok = true;
    } while (false);

    if (!ok) {
        esp_http_client_close(client);
        esp_http_client_cleanup(client);
        return false;
    }
    client_ = client;
    opened_ = true;
    firstRead_ = true;
    eof_ = false;
    failed_ = false;
    return true;
}

int NdStream::read(uint8_t* dst, size_t max) {
    if (!opened_ || failed_ || client_ == nullptr) {
        return -1;
    }
    if (eof_) {
        return 0;
    }
    if (dst == nullptr || max == 0) {
        return -1;
    }
    esp_http_client_handle_t client = static_cast<esp_http_client_handle_t>(client_);
    const int r = esp_http_client_read(client, reinterpret_cast<char*>(dst),
                                       static_cast<int>(max));
    if (r > 0) {
        if (firstRead_) {
            const bool id3 = r >= 3 && dst[0] == 'I' && dst[1] == 'D' && dst[2] == '3';
            const bool frame = r >= 2 && dst[0] == 0xFF && (dst[1] & 0xE0) == 0xE0;
            if (!id3 && !frame) {
                ESP_LOGW(kTag, "STREAM not mp3 first=%02x %02x", dst[0],
                         r >= 2 ? dst[1] : 0);
                failed_ = true;
                return -1;
            }
            firstRead_ = false;
        }
        return r;
    }
    if (r == 0) {
        if (!esp_http_client_is_complete_data_received(client)) {
            ESP_LOGW(kTag, "STREAM incomplete");
            failed_ = true;
            return -1;
        }
        eof_ = true;
        return 0;
    }
    ESP_LOGE(kTag, "STREAM read err=%d", r);
    failed_ = true;
    return -1;
}

void NdStream::close() {
    if (client_ != nullptr) {
        esp_http_client_handle_t client = static_cast<esp_http_client_handle_t>(client_);
        esp_http_client_close(client);
        esp_http_client_cleanup(client);
    }
    client_ = nullptr;
    opened_ = false;
    firstRead_ = true;
    eof_ = false;
    failed_ = false;
}

bool navidromeCover(const std::string& coverArtId, int side, uint8_t* rgb332Out,
                    std::string* error) {
    if (coverArtId.empty() || side < 8 || side > 128 || rgb332Out == nullptr) {
        setError(error, "Copertina non disponibile.");
        return false;
    }
    if (!navidromeConfigured()) {
        setError(error, "Navidrome non configurato.");
        return false;
    }
    const std::string extra =
        "id=" + urlEncode(coverArtId) + "&size=" + std::to_string(side);
    if (!httpGetText(endpoint("getCoverArt", extra, false), error)) {
        return false;
    }
    if (!orbit_bitchat::jpegToRgb332(reinterpret_cast<const uint8_t*>(s_body),
                                     s_bodyLen, side, rgb332Out)) {
        ESP_LOGW(kTag, "COVER decode failed bytes=%u side=%d",
                 static_cast<unsigned>(s_bodyLen), side);
        setError(error, "Copertina non disponibile.");
        return false;
    }
    return true;
}

}  
