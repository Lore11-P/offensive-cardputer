#include <algorithm>
#include <cerrno>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include <sys/stat.h>

#include <esp_crt_bundle.h>
#include <esp_heap_caps.h>
#include <esp_http_client.h>
#include <esp_log.h>

#include "AdsbParse.h"
#include "AirportsData.h"
#include "Display.h"
#include "Navigation.h"
#include "ToolsInternal.h"
#include "Ui.h"
#include "orbit_compat.h"
#include "orbit_store/Store.h"

namespace orbit_tools {
namespace {

constexpr size_t kMaxResponseBytes = 24 * 1024;
constexpr uint32_t kAutoRefreshMs = 30000;
constexpr uint32_t kMinRequestGapMs = 3000;
constexpr uint32_t kBackoffMs = 60000;
constexpr size_t kMaxConfigBytes = 512;
constexpr int kRadarCx = 58;
constexpr int kRadarCy = 74;
constexpr int kRadarRadius = 42;
constexpr int kPanelX = 110;
constexpr int kPanelChars = 21;
constexpr float kDegToRad = 0.01745329251994329577f;
constexpr const char* kTitle = "Radar ADS-B";
constexpr const char* kParent = "Strumenti";
constexpr const char* kDefaultUrl = "https://opendata.adsb.fi/api/v3";
constexpr const char* kConfigDir = "/sd/data";
constexpr const char* kConfigApiDir = "/sd/data/api";
constexpr const char* kConfigPath = "/sd/data/api/adsb";
constexpr const char* kConfigTmpPath = "/sd/data/api/adsb.tmp";

struct Config {
    std::string url = kDefaultUrl;
    float lat = 41.9f;
    float lon = 12.5f;
    int dist = 50;
};

enum class ConfigLoad {
    Loaded,
    Missing,
    Unavailable
};

struct AirportView {
    char code[4] = {};
    uint8_t rank = 2;
    float dst = 0.0f;
    float dir = 0.0f;
};

struct RadarState {
    Config cfg;
    std::vector<adsb::Plane> planes;
    std::vector<AirportView> airports;
    int sel = 0;
    std::string status;
    uint16_t statusColor = 0;
    bool pending = false;
    bool firstFetch = true;
    uint32_t lastFetch = 0;
};

uint32_t gLastRequest = 0;
uint32_t gBackoffUntil = 0;
bool gHasRequest = false;

bool reached(uint32_t now, uint32_t deadline) {
    return deadline == 0 || static_cast<int32_t>(now - deadline) >= 0;
}

bool gapReady(uint32_t now) {
    return !gHasRequest || now - gLastRequest >= kMinRequestGapMs;
}

uint32_t backoffRemaining(uint32_t now) {
    if (reached(now, gBackoffUntil)) {
        return 0;
    }
    return (gBackoffUntil - now + 999) / 1000;
}

std::string backoffText(uint32_t now) {
    char text[48];
    std::snprintf(text, sizeof(text), "Limite API, riprovo tra %u s",
                  static_cast<unsigned>(backoffRemaining(now)));
    return text;
}

bool parseNumberText(const std::string& text, double& out) {
    const char* start = text.c_str();
    char* end = nullptr;
    const double value = std::strtod(start, &end);
    if (end == start || !std::isfinite(value)) {
        return false;
    }
    while (*end == ' ' || *end == '\t') {
        ++end;
    }
    if (*end != '\0') {
        return false;
    }
    out = value;
    return true;
}

std::string trimText(const std::string& text) {
    size_t start = 0;
    size_t end = text.size();
    while (start < end && (text[start] == ' ' || text[start] == '\t' ||
                           text[start] == '\r' || text[start] == '\n')) {
        ++start;
    }
    while (end > start && (text[end - 1] == ' ' || text[end - 1] == '\t' ||
                           text[end - 1] == '\r' || text[end - 1] == '\n')) {
        --end;
    }
    return text.substr(start, end - start);
}

std::string normalizeUrl(const std::string& text) {
    std::string url = trimText(text);
    while (!url.empty() && url.back() == '/') {
        url.pop_back();
    }
    return url.empty() ? std::string(kDefaultUrl) : url;
}

ConfigLoad loadConfig(Config& cfg) {
    cfg = Config();
    if (!orbit_store::mountSd()) {
        return ConfigLoad::Unavailable;
    }
    FILE* file = std::fopen(kConfigPath, "rb");
    if (file == nullptr) {
        return errno == ENOENT ? ConfigLoad::Missing : ConfigLoad::Unavailable;
    }
    char buf[kMaxConfigBytes + 1];
    const size_t count = std::fread(buf, 1, kMaxConfigBytes, file);
    const bool readError = std::ferror(file) != 0;
    std::fclose(file);
    if (readError) {
        return ConfigLoad::Unavailable;
    }
    const std::string text(buf, count);
    bool latOk = false;
    bool lonOk = false;
    bool distOk = false;
    size_t pos = 0;
    if (text.size() >= 3 && static_cast<unsigned char>(text[0]) == 0xEF &&
        static_cast<unsigned char>(text[1]) == 0xBB &&
        static_cast<unsigned char>(text[2]) == 0xBF) {
        pos = 3;
    }
    while (pos <= text.size()) {
        size_t lineEnd = text.find('\n', pos);
        if (lineEnd == std::string::npos) {
            lineEnd = text.size();
        }
        const std::string line = trimText(text.substr(pos, lineEnd - pos));
        if (!line.empty()) {
            const size_t eq = line.find('=');
            if (eq != std::string::npos) {
                const std::string key = trimText(line.substr(0, eq));
                const std::string value = trimText(line.substr(eq + 1));
                double number = 0.0;
                if (key == "url") {
                    cfg.url = normalizeUrl(value);
                } else if (key == "lat") {
                    if (parseNumberText(value, number) && number >= -90.0 &&
                        number <= 90.0) {
                        cfg.lat = static_cast<float>(number);
                        latOk = true;
                    }
                } else if (key == "lon") {
                    if (parseNumberText(value, number) && number >= -180.0 &&
                        number <= 180.0) {
                        cfg.lon = static_cast<float>(number);
                        lonOk = true;
                    }
                } else if (key == "dist") {
                    if (parseNumberText(value, number) && number >= 1.0 &&
                        number <= 50.0 && std::floor(number) == number) {
                        cfg.dist = static_cast<int>(number);
                        distOk = true;
                    }
                }
            }
        }
        if (lineEnd >= text.size()) {
            break;
        }
        pos = lineEnd + 1;
    }
    return latOk && lonOk && distOk ? ConfigLoad::Loaded : ConfigLoad::Missing;
}

bool ensureConfigDirs() {
    if (mkdir(kConfigDir, 0755) != 0 && errno != EEXIST) {
        return false;
    }
    if (mkdir(kConfigApiDir, 0755) != 0 && errno != EEXIST) {
        return false;
    }
    return true;
}

bool writeWholeFile(const char* path, const std::string& content) {
    FILE* file = std::fopen(path, "wb");
    if (file == nullptr) {
        return false;
    }
    const bool written =
        std::fwrite(content.data(), 1, content.size(), file) == content.size();
    const bool closed = std::fclose(file) == 0;
    return written && closed;
}

bool saveConfig(const Config& cfg) {
    if (!orbit_store::mountSd() || !ensureConfigDirs()) {
        return false;
    }
    std::string content = "url=" + normalizeUrl(cfg.url) + "\n";
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%.5f", static_cast<double>(cfg.lat));
    content += "lat=";
    content += buf;
    content += "\n";
    std::snprintf(buf, sizeof(buf), "%.5f", static_cast<double>(cfg.lon));
    content += "lon=";
    content += buf;
    content += "\n";
    std::snprintf(buf, sizeof(buf), "%d", cfg.dist);
    content += "dist=";
    content += buf;
    content += "\n";
    if (writeWholeFile(kConfigTmpPath, content)) {
        if (std::rename(kConfigTmpPath, kConfigPath) == 0) {
            return true;
        }
        std::remove(kConfigTmpPath);
    }
    return writeWholeFile(kConfigPath, content);
}

void editConfig(Config& cfg) {
    bool changed = false;
    std::string value;
    char buf[32];
    double number = 0.0;

    std::snprintf(buf, sizeof(buf), "%.5f", static_cast<double>(cfg.lat));
    value = buf;
    if (textInput(kTitle, kParent, "Latitudine (-90..90)", value, 12)) {
        if (parseNumberText(value, number) && number >= -90.0 && number <= 90.0) {
            cfg.lat = static_cast<float>(number);
            changed = true;
        } else {
            ui::message(kTitle, {"!Latitudine non valida.", "Valori ammessi: -90..90"}, kParent);
        }
    }

    std::snprintf(buf, sizeof(buf), "%.5f", static_cast<double>(cfg.lon));
    value = buf;
    if (textInput(kTitle, kParent, "Longitudine (-180..180)", value, 12)) {
        if (parseNumberText(value, number) && number >= -180.0 && number <= 180.0) {
            cfg.lon = static_cast<float>(number);
            changed = true;
        } else {
            ui::message(kTitle, {"!Longitudine non valida.", "Valori ammessi: -180..180"}, kParent);
        }
    }

    std::snprintf(buf, sizeof(buf), "%d", cfg.dist);
    value = buf;
    if (textInput(kTitle, kParent, "Raggio NM (1..50)", value, 6)) {
        if (parseNumberText(value, number) && number >= 1.0 && number <= 50.0 &&
            std::floor(number) == number) {
            cfg.dist = static_cast<int>(number);
            changed = true;
        } else {
            ui::message(kTitle, {"!Raggio non valido.", "Valori ammessi: 1..50 NM"}, kParent);
        }
    }

    if (changed && !saveConfig(cfg)) {
        ui::message(kTitle, {"!Salvataggio non riuscito.", "microSD non scrivibile."}, kParent);
    }
}

bool httpGetAdsb(const Config& cfg, std::string& out, std::string& error, int& httpStatus) {
    httpStatus = 0;
    char tail[64];
    std::snprintf(tail, sizeof(tail), "/lat/%.5f/lon/%.5f/dist/%d",
                  static_cast<double>(cfg.lat), static_cast<double>(cfg.lon), cfg.dist);
    const std::string url = normalizeUrl(cfg.url) + tail;

    esp_http_client_config_t config = {};
    config.url = url.c_str();
    config.timeout_ms = 10000;
    config.buffer_size = 1024;
    config.crt_bundle_attach = esp_crt_bundle_attach;
    config.disable_auto_redirect = true;

    esp_http_client_handle_t client = esp_http_client_init(&config);
    if (client == nullptr) {
        error = "Client HTTP non disponibile.";
        return false;
    }
    esp_http_client_set_header(client, "User-Agent", "OrbitOS-ADSB");

    bool ok = false;
    out.clear();
    do {
        if (esp_http_client_open(client, 0) != ESP_OK) {
            error = "Server non raggiungibile.";
            break;
        }
        const int64_t contentLen = esp_http_client_fetch_headers(client);
        const int status = esp_http_client_get_status_code(client);
        httpStatus = status;
        if (status != 200) {
            error = "HTTP " + std::to_string(status);
            break;
        }
        if (contentLen > static_cast<int64_t>(kMaxResponseBytes)) {
            error = "Troppi aerei: riduci il raggio";
            break;
        }
        if (contentLen > 0) {
            out.reserve(static_cast<size_t>(contentLen));
        }
        char buffer[512];
        for (;;) {
            const int read = esp_http_client_read(client, buffer, sizeof(buffer));
            if (read < 0) {
                error = "Connessione interrotta.";
                break;
            }
            if (read == 0) {
                if (!esp_http_client_is_complete_data_received(client) ||
                    (contentLen > 0 && out.size() != static_cast<size_t>(contentLen))) {
                    error = "Connessione interrotta.";
                    break;
                }
                ok = true;
                break;
            }
            const size_t needed = out.size() + static_cast<size_t>(read);
            if (needed > kMaxResponseBytes) {
                error = "Troppi aerei: riduci il raggio";
                break;
            }
            if (needed > out.capacity()) {
                size_t want = out.capacity() + 4096;
                if (want < needed) {
                    want = needed;
                }
                if (want > kMaxResponseBytes) {
                    want = kMaxResponseBytes;
                }
                out.reserve(want);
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

void loadAirports(RadarState& st) {
    st.airports.clear();
    const size_t maxInRange = 64;
    const float span = st.cfg.dist / 60.0f + 0.05f;
    const int32_t minLat = static_cast<int32_t>(std::lround((st.cfg.lat - span) * 100000.0f));
    const int32_t maxLat = static_cast<int32_t>(std::lround((st.cfg.lat + span) * 100000.0f));
    size_t lo = 0;
    size_t hi = adsb::kAirportCount;
    while (lo < hi) {
        const size_t mid = lo + (hi - lo) / 2;
        if (adsb::kAirports[mid].lat < minLat) {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }
    for (size_t i = lo; i < adsb::kAirportCount && adsb::kAirports[i].lat <= maxLat; ++i) {
        const adsb::AirportRec& rec = adsb::kAirports[i];
        const float lat = static_cast<float>(rec.lat) / 100000.0f;
        const float lon = static_cast<float>(rec.lon) / 100000.0f;
        float dist = 0.0f;
        float bearing = 0.0f;
        adsb::detail::geoDistanceBearing(st.cfg.lat, st.cfg.lon, lat, lon, dist, bearing);
        if (!std::isfinite(dist) || !std::isfinite(bearing) || dist > static_cast<float>(st.cfg.dist)) {
            continue;
        }
        AirportView view;
        view.code[0] = rec.code[0];
        view.code[1] = rec.code[1];
        view.code[2] = rec.code[2];
        view.code[3] = '\0';
        view.rank = rec.rank;
        view.dst = dist;
        view.dir = bearing;
        st.airports.push_back(view);
        if (st.airports.size() >= maxInRange) {
            break;
        }
    }
    std::sort(st.airports.begin(), st.airports.end(),
              [](const AirportView& a, const AirportView& b) { return a.dst < b.dst; });
}

bool blipPoint(const Config& cfg, float dst, float dir, int& x, int& y) {
    if (!std::isfinite(dst) || !std::isfinite(dir)) {
        return false;
    }
    float frac = dst / static_cast<float>(cfg.dist);
    if (frac < 0.0f) {
        frac = 0.0f;
    }
    if (frac > 1.0f) {
        frac = 1.0f;
    }
    const float angle = dir * kDegToRad;
    x = kRadarCx + static_cast<int>(std::lround(std::sin(angle) * frac * kRadarRadius));
    y = kRadarCy - static_cast<int>(std::lround(std::cos(angle) * frac * kRadarRadius));
    return true;
}

struct LabelRect {
    int x0;
    int y0;
    int x1;
    int y1;
};

bool overlaps(const LabelRect& a, const LabelRect& b) {
    return !(a.x1 <= b.x0 || b.x1 <= a.x0 || a.y1 <= b.y0 || b.y1 <= a.y0);
}

uint16_t altitudeColor(const adsb::Plane& plane) {
    if (plane.ground) {
        return display::C(display::T_dim);
    }
    if (!plane.hasAlt) {
        return display::C(display::T_text);
    }
    if (plane.altFt < 5000.0f) {
        return display::C(display::T_ok);
    }
    if (plane.altFt < 20000.0f) {
        return display::C(display::T_acc);
    }
    if (plane.altFt < 35000.0f) {
        return display::C(display::T_warn);
    }
    return display::C(display::T_err);
}

std::string planeLabel(const adsb::Plane& plane) {
    std::string label;
    for (char c : plane.flight) {
        if (static_cast<unsigned char>(c) > 0x20 && static_cast<unsigned char>(c) < 0x7F &&
            c != '@') {
            label.push_back(c);
        }
    }
    if (!label.empty()) {
        return label;
    }
    for (char c : plane.reg) {
        if (static_cast<unsigned char>(c) > 0x20 && static_cast<unsigned char>(c) < 0x7F) {
            label.push_back(c);
        }
    }
    if (!label.empty()) {
        return label;
    }
    return plane.hex;
}

std::string cutText(const std::string& text, int maxWidth, uint8_t font) {
    if (display::textWidth(text, font) <= maxWidth) {
        return text;
    }
    std::string out = text;
    while (!out.empty() && display::textWidth(out + "..", font) > maxWidth) {
        out.pop_back();
    }
    out += "..";
    return out;
}

void wrapStatus(const std::string& text, std::string& line1, std::string& line2) {
    line1.clear();
    line2.clear();
    std::string* target = &line1;
    size_t pos = 0;
    while (pos < text.size()) {
        while (pos < text.size() && text[pos] == ' ') {
            ++pos;
        }
        size_t end = pos;
        while (end < text.size() && text[end] != ' ') {
            ++end;
        }
        if (end == pos) {
            break;
        }
        const std::string word = text.substr(pos, end - pos);
        pos = end;
        const size_t extra = target->empty() ? 0 : 1;
        if (target->size() + extra + word.size() <= kPanelChars) {
            if (extra != 0) {
                target->push_back(' ');
            }
            *target += word;
        } else if (target == &line1) {
            target = &line2;
            *target = word;
        } else {
            break;
        }
    }
}

void drawRadar(const RadarState& st) {
    display::clear(display::C(display::T_bg));
    display::header(kTitle, kParent);

    auto& g = display::g();
    const uint16_t ring = display::C(display::T_line);
    const uint16_t grid = display::C(display::T_line2);
    g.drawCircle(kRadarCx, kRadarCy, kRadarRadius, ring);
    g.drawCircle(kRadarCx, kRadarCy, kRadarRadius * 2 / 3, grid);
    g.drawCircle(kRadarCx, kRadarCy, kRadarRadius / 3, grid);
    g.drawFastHLine(kRadarCx - kRadarRadius, kRadarCy, kRadarRadius * 2 + 1, grid);
    g.drawFastVLine(kRadarCx, kRadarCy - kRadarRadius, kRadarRadius * 2 + 1, grid);
    display::text(kRadarCx - 3, kRadarCy - kRadarRadius - 9, "N", display::C(display::T_dim), 0);

    const int panelRight = display::width() - 4;
    const int panelWidth = panelRight - kPanelX;
    const int footerTop = display::height() - 12;
    g.drawFastVLine(kPanelX - 4, 24, footerTop - 26, display::C(display::T_line));

    const uint16_t airportColor = display::C(display::T_sec);
    std::vector<LabelRect> blocked;
    for (const adsb::Plane& plane : st.planes) {
        int px = 0;
        int py = 0;
        if (blipPoint(st.cfg, plane.dst, plane.dir, px, py)) {
            blocked.push_back({px - 3, py - 3, px + 4, py + 4});
        }
    }
    for (const AirportView& ap : st.airports) {
        int x = 0;
        int y = 0;
        if (!blipPoint(st.cfg, ap.dst, ap.dir, x, y)) {
            continue;
        }
        g.drawRect(x - 1, y - 1, 3, 3, airportColor);
        g.drawPixel(x, y, airportColor);
    }
    const int radarMinX = kRadarCx - kRadarRadius;
    const int radarMaxX = kRadarCx + kRadarRadius;
    const int radarMinY = kRadarCy - kRadarRadius;
    for (const AirportView& ap : st.airports) {
        if (ap.rank > 1) {
            continue;
        }
        int x = 0;
        int y = 0;
        if (!blipPoint(st.cfg, ap.dst, ap.dir, x, y)) {
            continue;
        }
        const std::string code(ap.code);
        const int w = display::textWidth(code, 0);
        int tx = x + 4;
        if (tx + w > radarMaxX) {
            tx = x - 4 - w;
        }
        if (tx < radarMinX) {
            tx = radarMinX;
        }
        if (tx + w > radarMaxX) {
            tx = radarMaxX - w;
        }
        int ty = y - 4;
        if (ty < radarMinY) {
            ty = y + 3;
        }
        const LabelRect box{tx - 1, ty - 1, tx + w + 1, ty + 8};
        bool clash = false;
        for (const LabelRect& b : blocked) {
            if (overlaps(box, b)) {
                clash = true;
                break;
            }
        }
        if (clash) {
            continue;
        }
        blocked.push_back(box);
        display::text(tx, ty, code, display::C(display::T_dim), 0);
    }

    const adsb::Plane* selected = nullptr;
    if (st.sel >= 0 && st.sel < static_cast<int>(st.planes.size())) {
        selected = &st.planes[st.sel];
    }

    auto drawBlip = [&](const adsb::Plane& plane, bool isSelected) {
        if (!std::isfinite(plane.dst) || !std::isfinite(plane.dir)) {
            return;
        }
        float frac = plane.dst / static_cast<float>(st.cfg.dist);
        if (frac < 0.0f) {
            frac = 0.0f;
        }
        if (frac > 1.0f) {
            frac = 1.0f;
        }
        const float angle = plane.dir * kDegToRad;
        const int x = kRadarCx +
                      static_cast<int>(std::lround(std::sin(angle) * frac * kRadarRadius));
        const int y = kRadarCy -
                      static_cast<int>(std::lround(std::cos(angle) * frac * kRadarRadius));
        const uint16_t color = altitudeColor(plane);
        if (plane.hasTrack && std::isfinite(plane.track)) {
            const float heading = plane.track * kDegToRad;
            const int hx = x + static_cast<int>(std::lround(std::sin(heading) * 4.0f));
            const int hy = y - static_cast<int>(std::lround(std::cos(heading) * 4.0f));
            g.drawLine(x, y, hx, hy, isSelected ? display::C(display::T_hi) : color);
        }
        g.fillRect(x - 1, y - 1, 2, 2, color);
        if (isSelected) {
            g.drawCircle(x, y, 4, display::C(display::T_hi));
        }
    };

    for (const adsb::Plane& plane : st.planes) {
        if (&plane != selected) {
            drawBlip(plane, false);
        }
    }
    if (selected != nullptr) {
        drawBlip(*selected, true);
    }

    display::text(kPanelX, 24, "Dati: adsb.fi", display::C(display::T_acc), 0);
    char radiusText[16];
    std::snprintf(radiusText, sizeof(radiusText), "R %dNM", st.cfg.dist);
    display::text(panelRight - display::textWidth(radiusText, 0), 24, radiusText,
                  display::C(display::T_dim), 0);

    std::string line1;
    std::string line2;
    wrapStatus(st.status, line1, line2);
    display::text(kPanelX, 35, cutText(line1, panelWidth, 0), st.statusColor, 0);
    if (!line2.empty()) {
        display::text(kPanelX, 45, cutText(line2, panelWidth, 0), st.statusColor, 0);
    }

    g.drawFastHLine(kPanelX, 55, panelWidth, display::C(display::T_line));

    if (selected != nullptr) {
        const adsb::Plane& plane = *selected;
        display::text(kPanelX, 58, cutText(planeLabel(plane), panelWidth, 2),
                      display::C(display::T_hi), 2);

        std::string typeLine = plane.type.empty() ? "--" : plane.type;
        if (!plane.reg.empty()) {
            typeLine += "  " + plane.reg;
        }
        display::text(kPanelX, 70, cutText(typeLine, panelWidth, 0), display::C(display::T_text), 0);

        char line[64];
        if (plane.ground) {
            std::snprintf(line, sizeof(line), "GND");
        } else if (plane.hasAlt) {
            std::snprintf(line, sizeof(line), "%d ft", static_cast<int>(std::lround(plane.altFt)));
        } else {
            std::snprintf(line, sizeof(line), "-- ft");
        }
        if (plane.hasTrack) {
            const size_t len = std::strlen(line);
            std::snprintf(line + len, sizeof(line) - len, "  trk %03d",
                          static_cast<int>(std::lround(plane.track)) % 360);
        }
        display::text(kPanelX, 80, cutText(line, panelWidth, 0), altitudeColor(plane), 0);

        if (plane.hasGs) {
            std::snprintf(line, sizeof(line), "%d kt  %.1f NM",
                          static_cast<int>(std::lround(plane.gs)), static_cast<double>(plane.dst));
        } else {
            std::snprintf(line, sizeof(line), "-- kt  %.1f NM", static_cast<double>(plane.dst));
        }
        display::text(kPanelX, 90, cutText(line, panelWidth, 0), display::C(display::T_text), 0);

        if (plane.hasSquawk && !plane.squawk.empty()) {
            std::snprintf(line, sizeof(line), "dir %03d  sq %.8s",
                          static_cast<int>(std::lround(plane.dir)) % 360, plane.squawk.c_str());
        } else {
            std::snprintf(line, sizeof(line), "dir %03d",
                          static_cast<int>(std::lround(plane.dir)) % 360);
        }
        display::text(kPanelX, 100, cutText(line, panelWidth, 0), display::C(display::T_text), 0);

        std::snprintf(line, sizeof(line), "%d/%u  %.8s", st.sel + 1,
                      static_cast<unsigned>(st.planes.size()), plane.hex.c_str());
        display::text(kPanelX, 110, cutText(line, panelWidth, 0), display::C(display::T_dim), 0);
    }

    display::footer("SU/GIU=sel INVIO=agg C=cfg `=esci");
}

void requestUpdate(RadarState& st) {
    st.status = "Aggiorno...";
    st.statusColor = display::C(display::T_warn);
    drawRadar(st);
    display::push();

    const bool diagnose = st.firstFetch;
    if (diagnose) {
        ESP_LOGI("adsb", "heap pre fetch free=%u largest=%u",
                 static_cast<unsigned>(esp_get_free_heap_size()),
                 static_cast<unsigned>(heap_caps_get_largest_free_block(MALLOC_CAP_8BIT)));
    }

    std::string status;
    uint16_t color = display::C(display::T_err);
    int httpStatus = 0;
    bool rateLimited = false;
    bool clearBackoff = false;
    {
        std::string raw;
        std::string error;
        if (!httpGetAdsb(st.cfg, raw, error, httpStatus)) {
            status = error;
            if (httpStatus >= 400 && httpStatus < 500) {
                rateLimited = true;
            }
        } else {
            clearBackoff = true;
            std::vector<adsb::Plane> parsed;
            bool hadEntries = false;
            const adsb::ParseStatus result = adsb::parse(
                raw, st.cfg.lat, st.cfg.lon, static_cast<float>(st.cfg.dist), parsed,
                &hadEntries);
            if (result == adsb::ParseStatus::Ok) {
                std::string keepHex;
                if (!st.planes.empty() && st.sel >= 0 &&
                    st.sel < static_cast<int>(st.planes.size())) {
                    keepHex = st.planes[st.sel].hex;
                }
                st.planes.swap(parsed);
                st.sel = 0;
                if (!keepHex.empty()) {
                    for (size_t i = 0; i < st.planes.size(); ++i) {
                        if (st.planes[i].hex == keepHex) {
                            st.sel = static_cast<int>(i);
                            break;
                        }
                    }
                }
                char count[32];
                std::snprintf(count, sizeof(count), "%u %s",
                              static_cast<unsigned>(st.planes.size()),
                              st.planes.size() == 1 ? "aereo" : "aerei");
                status = count;
                color = display::C(display::T_ok);
            } else if (result == adsb::ParseStatus::Empty) {
                st.planes.clear();
                st.sel = 0;
                status = hadEntries ? "Nessun aereo con posizione" : "Nessun aereo nel raggio";
                color = display::C(display::T_dim);
            } else if (result == adsb::ParseStatus::TooMany) {
                status = "Troppi aerei: riduci il raggio";
            } else {
                status = "Risposta non valida";
            }
        }
    }

    gLastRequest = millis();
    gHasRequest = true;
    st.lastFetch = gLastRequest;
    if (rateLimited) {
        gBackoffUntil = gLastRequest + kBackoffMs;
        if (httpStatus == 429) {
            status = backoffText(gLastRequest);
        } else {
            char limited[64];
            std::snprintf(limited, sizeof(limited), "HTTP %d, riprovo tra %u s", httpStatus,
                          static_cast<unsigned>(kBackoffMs / 1000));
            status = limited;
        }
    } else if (clearBackoff) {
        gBackoffUntil = 0;
    }

    if (diagnose) {
        ESP_LOGI("adsb", "heap post fetch free=%u largest=%u planes=%u",
                 static_cast<unsigned>(esp_get_free_heap_size()),
                 static_cast<unsigned>(heap_caps_get_largest_free_block(MALLOC_CAP_8BIT)),
                 static_cast<unsigned>(st.planes.size()));
        st.firstFetch = false;
    }
    st.status = status;
    st.statusColor = color;
    drawRadar(st);
    display::push();
}

void manualUpdate(RadarState& st) {
    const uint32_t now = millis();
    if (!reached(now, gBackoffUntil)) {
        st.pending = false;
        st.status = backoffText(now);
        st.statusColor = display::C(display::T_err);
        drawRadar(st);
        display::push();
        return;
    }
    if (!gapReady(now)) {
        st.pending = true;
        st.status = "Attendi...";
        st.statusColor = display::C(display::T_warn);
        drawRadar(st);
        display::push();
        return;
    }
    st.pending = false;
    requestUpdate(st);
}

}  

void adsbRadar() {
    Config cfg;
    const ConfigLoad loaded = loadConfig(cfg);
    if (loaded == ConfigLoad::Unavailable) {
        ui::message(kTitle, {"!microSD non disponibile.", "Inserisci la scheda SD e riprova."},
                    kParent);
        return;
    }
    if (loaded == ConfigLoad::Missing) {
        editConfig(cfg);
        saveConfig(cfg);
    }

    display::clear(display::C(display::T_bg));
    display::header(kTitle, kParent);
    display::textCentered(58, "Connessione WiFi...", display::C(display::T_warn), 2);
    display::footer("Attendere");
    display::push();

    std::string error;
    if (!orbit_store::ensureWifi(&error)) {
        std::vector<std::string> lines;
        lines.push_back("!WiFi non connesso.");
        if (!error.empty()) {
            lines.push_back(asciiSnippet(error, 36));
        }
        lines.push_back("Configura WiFi in Impostazioni");
        ui::message(kTitle, lines, kParent);
        orbit_store::wifiShutdownDriver();
        return;
    }

    navigation::waitRelease();
    RadarState st;
    st.cfg = cfg;
    loadAirports(st);
    requestUpdate(st);
    uint16_t lastBattery = display::batterySignature();
    uint32_t lastStatus = millis();

    for (;;) {
        const uint32_t now = millis();
        if (now - lastStatus >= 500) {
            lastStatus = now;
            refreshHeader(kTitle, kParent, lastBattery);
        }
        const bool autoDue = now - st.lastFetch >= kAutoRefreshMs &&
                             reached(now, gBackoffUntil) && gapReady(now);
        const bool pendingDue =
            st.pending && reached(now, gBackoffUntil) && now - st.lastFetch >= kMinRequestGapMs;
        if (autoDue || pendingDue) {
            st.pending = false;
            requestUpdate(st);
            lastBattery = display::batterySignature();
            lastStatus = millis();
            continue;
        }

        const navigation::EventData ev = navigation::poll();
        if (ev.type == navigation::Event::Back) {
            break;
        }
        if (ev.type == navigation::Event::Up || ev.type == navigation::Event::Left) {
            if (!st.planes.empty()) {
                const int count = static_cast<int>(st.planes.size());
                st.sel = (st.sel + count - 1) % count;
                drawRadar(st);
                display::push();
                lastBattery = display::batterySignature();
            }
        } else if (ev.type == navigation::Event::Down || ev.type == navigation::Event::Right) {
            if (!st.planes.empty()) {
                const int count = static_cast<int>(st.planes.size());
                st.sel = (st.sel + 1) % count;
                drawRadar(st);
                display::push();
                lastBattery = display::batterySignature();
            }
        } else if (ev.type == navigation::Event::Select) {
            manualUpdate(st);
            lastBattery = display::batterySignature();
            lastStatus = millis();
        } else if (ev.type == navigation::Event::Text && (ev.ch == 'c' || ev.ch == 'C')) {
            editConfig(st.cfg);
            loadAirports(st);
            drawRadar(st);
            display::push();
            manualUpdate(st);
            lastBattery = display::batterySignature();
            lastStatus = millis();
        }
        delay(20);
    }
    navigation::waitRelease();
    orbit_store::wifiShutdownDriver();
}

}  
