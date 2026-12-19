#include "Navidrome.h"

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include <cJSON.h>
#include <esp_crt_bundle.h>
#include <esp_http_client.h>
#include <esp_log.h>
#include <esp_random.h>
#include <mbedtls/md.h>

#include "orbit_settings/Settings.h"

namespace orbit_audio {
namespace {

constexpr const char* kTag = "navidrome";
constexpr const char* kClient = "OrbitOS";
constexpr const char* kApiVersion = "1.16.1";
constexpr size_t kMaxJsonBytes = 48 * 1024;
constexpr size_t kMaxAlbums = 40;
constexpr size_t kProgressStep = 64 * 1024;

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
        return std::string();
    }
    return hexString(digest, sizeof(digest));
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
    const std::string token = md5Hex(orbit_settings::navidromePassword() + salt);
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

bool httpGetText(const std::string& url, std::string& out, std::string* error) {
    esp_http_client_config_t config = {};
    config.url = url.c_str();
    config.timeout_ms = 15000;
    config.buffer_size = 2048;
    config.crt_bundle_attach = esp_crt_bundle_attach;
    config.disable_auto_redirect = true;
    esp_http_client_handle_t client = esp_http_client_init(&config);
    if (client == nullptr) {
        setError(error, "Client HTTP non disponibile.");
        return false;
    }
    esp_http_client_set_header(client, "User-Agent", kClient);

    bool ok = false;
    do {
        if (esp_http_client_open(client, 0) != ESP_OK) {
            setError(error, "Server non raggiungibile.");
            break;
        }
        esp_http_client_fetch_headers(client);
        const int status = esp_http_client_get_status_code(client);
        if (status != 200) {
            setError(error, "HTTP " + std::to_string(status));
            break;
        }
        out.clear();
        char buffer[512];
        for (;;) {
            const int read = esp_http_client_read(client, buffer, sizeof(buffer));
            if (read < 0) {
                setError(error, "Lettura interrotta.");
                break;
            }
            if (read == 0) {
                ok = true;
                break;
            }
            if (out.size() + static_cast<size_t>(read) > kMaxJsonBytes) {
                setError(error, "Risposta troppo grande.");
                break;
            }
            out.append(buffer, static_cast<size_t>(read));
        }
    } while (false);

    esp_http_client_close(client);
    esp_http_client_cleanup(client);
    if (!ok) {
        out.clear();
    }
    return ok;
}

std::string jsonString(const cJSON* object, const char* key) {
    if (object == nullptr) {
        return std::string();
    }
    const cJSON* item = cJSON_GetObjectItemCaseSensitive(object, key);
    return cJSON_IsString(item) && item->valuestring != nullptr ? item->valuestring
                                                                 : std::string();
}

int jsonInt(const cJSON* object, const char* key) {
    if (object == nullptr) {
        return 0;
    }
    const cJSON* item = cJSON_GetObjectItemCaseSensitive(object, key);
    return cJSON_IsNumber(item) ? static_cast<int>(item->valuedouble) : 0;
}

bool parseEnvelope(const cJSON* root, const cJSON** response, std::string* error) {
    const cJSON* envelope = cJSON_GetObjectItemCaseSensitive(root, "subsonic-response");
    if (!cJSON_IsObject(envelope)) {
        setError(error, "Risposta non Subsonic.");
        return false;
    }
    const cJSON* status = cJSON_GetObjectItemCaseSensitive(envelope, "status");
    if (!cJSON_IsString(status) || std::strcmp(status->valuestring, "ok") != 0) {
        const cJSON* detail = cJSON_GetObjectItemCaseSensitive(envelope, "error");
        const std::string message = jsonString(detail, "message");
        setError(error, message.empty() ? "Richiesta rifiutata dal server." : message);
        return false;
    }
    *response = envelope;
    return true;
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
    std::string body;
    if (!httpGetText(endpoint("ping", ""), body, error)) {
        return false;
    }
    cJSON* root = cJSON_Parse(body.c_str());
    if (root == nullptr) {
        setError(error, "Risposta JSON non valida.");
        return false;
    }
    const cJSON* response = nullptr;
    const bool ok = parseEnvelope(root, &response, error);
    cJSON_Delete(root);
    return ok;
}

bool navidromeAlbums(std::vector<NdAlbum>& out, std::string* error) {
    if (!navidromeConfigured()) {
        setError(error, "Navidrome non configurato.");
        return false;
    }
    const std::string query =
        "type=alphabeticalByName&size=" + std::to_string(kMaxAlbums) + "&offset=0";
    std::string body;
    if (!httpGetText(endpoint("getAlbumList2", query), body, error)) {
        return false;
    }
    cJSON* root = cJSON_Parse(body.c_str());
    if (root == nullptr) {
        setError(error, "Risposta JSON non valida.");
        return false;
    }
    const cJSON* response = nullptr;
    const bool ok = parseEnvelope(root, &response, error);
    if (ok) {
        out.clear();
        const cJSON* list = cJSON_GetObjectItemCaseSensitive(response, "albumList2");
        const cJSON* albums = cJSON_GetObjectItemCaseSensitive(list, "album");
        const cJSON* item = nullptr;
        cJSON_ArrayForEach(item, albums) {
            if (out.size() >= kMaxAlbums) {
                break;
            }
            NdAlbum album;
            album.id = jsonString(item, "id");
            album.name = jsonString(item, "name");
            album.artist = jsonString(item, "artist");
            album.songCount = jsonInt(item, "songCount");
            if (album.id.empty() || album.name.empty()) {
                continue;
            }
            out.push_back(album);
        }
    }
    cJSON_Delete(root);
    return ok;
}

bool navidromeAlbumSongs(const std::string& albumId, std::vector<NdSong>& out,
                         std::string* error) {
    if (!navidromeConfigured()) {
        setError(error, "Navidrome non configurato.");
        return false;
    }
    std::string body;
    if (!httpGetText(endpoint("getAlbum", "id=" + urlEncode(albumId)), body, error)) {
        return false;
    }
    cJSON* root = cJSON_Parse(body.c_str());
    if (root == nullptr) {
        setError(error, "Risposta JSON non valida.");
        return false;
    }
    const cJSON* response = nullptr;
    const bool ok = parseEnvelope(root, &response, error);
    if (ok) {
        out.clear();
        const cJSON* album = cJSON_GetObjectItemCaseSensitive(response, "album");
        const cJSON* songs = cJSON_GetObjectItemCaseSensitive(album, "song");
        const cJSON* item = nullptr;
        cJSON_ArrayForEach(item, songs) {
            NdSong song;
            song.id = jsonString(item, "id");
            song.title = jsonString(item, "title");
            song.suffix = jsonString(item, "suffix");
            song.duration = jsonInt(item, "duration");
            if (song.id.empty()) {
                continue;
            }
            if (song.title.empty()) {
                song.title = "Senza titolo";
            }
            out.push_back(song);
        }
    }
    cJSON_Delete(root);
    return ok;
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
    config.url = url.c_str();
    config.timeout_ms = 30000;
    config.buffer_size = 2048;
    config.crt_bundle_attach = esp_crt_bundle_attach;
    config.disable_auto_redirect = true;
    esp_http_client_handle_t client = esp_http_client_init(&config);
    if (client == nullptr) {
        setError(error, "Client HTTP non disponibile.");
        return false;
    }
    esp_http_client_set_header(client, "User-Agent", kClient);

    FILE* file = nullptr;
    bool ok = false;
    do {
        if (esp_http_client_open(client, 0) != ESP_OK) {
            setError(error, "Server non raggiungibile.");
            break;
        }
        esp_http_client_fetch_headers(client);
        const int status = esp_http_client_get_status_code(client);
        if (status != 200) {
            setError(error, "HTTP " + std::to_string(status));
            break;
        }
        const int64_t contentLength = esp_http_client_get_content_length(client);
        const size_t total = contentLength > 0 ? static_cast<size_t>(contentLength) : 0;
        file = std::fopen(destPath.c_str(), "wb");
        if (file == nullptr) {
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
                setError(error, "Download interrotto.");
                break;
            }
            if (read == 0) {
                readOk = true;
                break;
            }
            if (std::fwrite(buffer, 1, static_cast<size_t>(read), file) !=
                static_cast<size_t>(read)) {
                setError(error, "Scrittura su microSD fallita.");
                break;
            }
            done += static_cast<size_t>(read);
            if (progress && done - reported >= kProgressStep) {
                reported = done;
                progress(done, total);
            }
        }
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

}  