#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace orbit_tools {
namespace adsb {

constexpr size_t kMaxPlanes = 40;
constexpr float kPi = 3.14159265358979323846f;
constexpr float kEarthRadiusNm = 3440.065f;

enum class ParseStatus {
    Ok,
    Empty,
    TooMany,
    Invalid
};

struct Plane {
    std::string hex;
    std::string flight;
    std::string reg;
    std::string type;
    std::string squawk;
    float lat = 0.0f;
    float lon = 0.0f;
    float altFt = 0.0f;
    float gs = 0.0f;
    float track = 0.0f;
    float dst = 0.0f;
    float dir = 0.0f;
    bool hasLat = false;
    bool hasLon = false;
    bool hasAlt = false;
    bool ground = false;
    bool hasGs = false;
    bool hasTrack = false;
    bool hasDst = false;
    bool hasDir = false;
    bool hasSquawk = false;
};

namespace detail {

inline void skipWs(const char*& p, const char* end) {
    while (p < end && (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r')) {
        ++p;
    }
}

inline int hexValue(char c) {
    if (c >= '0' && c <= '9') {
        return c - '0';
    }
    if (c >= 'a' && c <= 'f') {
        return c - 'a' + 10;
    }
    if (c >= 'A' && c <= 'F') {
        return c - 'A' + 10;
    }
    return -1;
}

inline void appendUtf8(std::string& out, unsigned cp) {
    if (cp > 0x10FFFFu || (cp >= 0xD800u && cp <= 0xDFFFu)) {
        out.push_back('?');
    } else if (cp < 0x80u) {
        out.push_back(static_cast<char>(cp));
    } else if (cp < 0x800u) {
        out.push_back(static_cast<char>(0xC0u | (cp >> 6)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    } else if (cp < 0x10000u) {
        out.push_back(static_cast<char>(0xE0u | (cp >> 12)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    } else {
        out.push_back(static_cast<char>(0xF0u | (cp >> 18)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 12) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    }
}

inline bool readString(const char*& p, const char* end, std::string* out) {
    if (p >= end || *p != '"') {
        return false;
    }
    ++p;
    if (out != nullptr) {
        out->clear();
    }
    while (p < end) {
        const unsigned char c = static_cast<unsigned char>(*p++);
        if (c == '"') {
            return true;
        }
        if (c < 0x20) {
            return false;
        }
        if (c != '\\') {
            if (out != nullptr) {
                out->push_back(static_cast<char>(c));
            }
            continue;
        }
        if (p >= end) {
            return false;
        }
        const char esc = *p++;
        char simple = 0;
        switch (esc) {
            case '"':
                simple = '"';
                break;
            case '\\':
                simple = '\\';
                break;
            case '/':
                simple = '/';
                break;
            case 'b':
                simple = '\b';
                break;
            case 'f':
                simple = '\f';
                break;
            case 'n':
                simple = '\n';
                break;
            case 'r':
                simple = '\r';
                break;
            case 't':
                simple = '\t';
                break;
            case 'u': {
                unsigned cp = 0;
                for (int i = 0; i < 4; ++i) {
                    if (p >= end) {
                        return false;
                    }
                    const int h = hexValue(*p++);
                    if (h < 0) {
                        return false;
                    }
                    cp = (cp << 4) | static_cast<unsigned>(h);
                }
                if (cp >= 0xD800u && cp <= 0xDBFFu && end - p >= 6 && p[0] == '\\' && p[1] == 'u') {
                    unsigned lo = 0;
                    bool ok = true;
                    for (int i = 0; i < 4; ++i) {
                        const int h = hexValue(p[2 + i]);
                        if (h < 0) {
                            ok = false;
                            break;
                        }
                        lo = (lo << 4) | static_cast<unsigned>(h);
                    }
                    if (ok && lo >= 0xDC00u && lo <= 0xDFFFu) {
                        p += 6;
                        cp = 0x10000u + ((cp - 0xD800u) << 10) + (lo - 0xDC00u);
                    }
                }
                if (out != nullptr) {
                    appendUtf8(*out, cp);
                }
                continue;
            }
            default:
                return false;
        }
        if (out != nullptr) {
            out->push_back(simple);
        }
    }
    return false;
}

inline bool readNumber(const char*& p, const char* end, float& out) {
    skipWs(p, end);
    if (p >= end || !(*p == '-' || (*p >= '0' && *p <= '9'))) {
        return false;
    }
    char* numEnd = nullptr;
    const double value = std::strtod(p, &numEnd);
    if (numEnd == p || numEnd > end || !std::isfinite(value)) {
        return false;
    }
    p = numEnd;
    out = static_cast<float>(value);
    return true;
}

inline bool skipValue(const char*& p, const char* end, int depth) {
    if (depth > 32) {
        return false;
    }
    skipWs(p, end);
    if (p >= end) {
        return false;
    }
    const char c = *p;
    if (c == '"') {
        return readString(p, end, nullptr);
    }
    if (c == '{') {
        ++p;
        skipWs(p, end);
        if (p < end && *p == '}') {
            ++p;
            return true;
        }
        for (;;) {
            skipWs(p, end);
            if (!readString(p, end, nullptr)) {
                return false;
            }
            skipWs(p, end);
            if (p >= end || *p != ':') {
                return false;
            }
            ++p;
            if (!skipValue(p, end, depth + 1)) {
                return false;
            }
            skipWs(p, end);
            if (p >= end) {
                return false;
            }
            if (*p == ',') {
                ++p;
                continue;
            }
            if (*p == '}') {
                ++p;
                return true;
            }
            return false;
        }
    }
    if (c == '[') {
        ++p;
        skipWs(p, end);
        if (p < end && *p == ']') {
            ++p;
            return true;
        }
        for (;;) {
            if (!skipValue(p, end, depth + 1)) {
                return false;
            }
            skipWs(p, end);
            if (p >= end) {
                return false;
            }
            if (*p == ',') {
                ++p;
                continue;
            }
            if (*p == ']') {
                ++p;
                return true;
            }
            return false;
        }
    }
    if (c == 't') {
        if (end - p >= 4 && std::memcmp(p, "true", 4) == 0) {
            p += 4;
            return true;
        }
        return false;
    }
    if (c == 'f') {
        if (end - p >= 5 && std::memcmp(p, "false", 5) == 0) {
            p += 5;
            return true;
        }
        return false;
    }
    if (c == 'n') {
        if (end - p >= 4 && std::memcmp(p, "null", 4) == 0) {
            p += 4;
            return true;
        }
        return false;
    }
    if (c == '-' || (c >= '0' && c <= '9')) {
        char* numEnd = nullptr;
        const double value = std::strtod(p, &numEnd);
        if (numEnd == p || numEnd > end || !std::isfinite(value)) {
            return false;
        }
        p = numEnd;
        return true;
    }
    return false;
}

inline bool isGround(const std::string& text) {
    if (text.size() != 6) {
        return false;
    }
    const char* word = "ground";
    for (size_t i = 0; i < 6; ++i) {
        char c = text[i];
        if (c >= 'A' && c <= 'Z') {
            c = static_cast<char>(c + 32);
        }
        if (c != word[i]) {
            return false;
        }
    }
    return true;
}

inline bool readStringField(const char*& p, const char* end, std::string& out) {
    skipWs(p, end);
    if (p < end && *p == '"') {
        return readString(p, end, &out);
    }
    return skipValue(p, end, 1);
}

inline bool readNumberField(const char*& p, const char* end, float& out, bool& has) {
    skipWs(p, end);
    if (p < end && (*p == '-' || (*p >= '0' && *p <= '9'))) {
        if (!readNumber(p, end, out)) {
            return false;
        }
        has = true;
        return true;
    }
    return skipValue(p, end, 1);
}

inline bool parsePlane(const char*& p, const char* end, Plane& pl) {
    if (p >= end || *p != '{') {
        return false;
    }
    ++p;
    skipWs(p, end);
    if (p < end && *p == '}') {
        ++p;
        return true;
    }
    for (;;) {
        skipWs(p, end);
        std::string key;
        if (!readString(p, end, &key)) {
            return false;
        }
        skipWs(p, end);
        if (p >= end || *p != ':') {
            return false;
        }
        ++p;
        skipWs(p, end);
        if (p >= end) {
            return false;
        }
        if (key == "hex") {
            if (!readStringField(p, end, pl.hex)) {
                return false;
            }
        } else if (key == "flight") {
            if (!readStringField(p, end, pl.flight)) {
                return false;
            }
        } else if (key == "r") {
            if (!readStringField(p, end, pl.reg)) {
                return false;
            }
        } else if (key == "t") {
            if (!readStringField(p, end, pl.type)) {
                return false;
            }
        } else if (key == "squawk") {
            if (!readStringField(p, end, pl.squawk)) {
                return false;
            }
        } else if (key == "alt_baro") {
            if (*p == '"') {
                std::string text;
                if (!readString(p, end, &text)) {
                    return false;
                }
                if (isGround(text)) {
                    pl.ground = true;
                }
            } else if (*p == '-' || (*p >= '0' && *p <= '9')) {
                float value = 0.0f;
                if (!readNumber(p, end, value)) {
                    return false;
                }
                pl.altFt = value;
                pl.hasAlt = true;
            } else if (!skipValue(p, end, 1)) {
                return false;
            }
        } else if (key == "lat") {
            if (!readNumberField(p, end, pl.lat, pl.hasLat)) {
                return false;
            }
        } else if (key == "lon") {
            if (!readNumberField(p, end, pl.lon, pl.hasLon)) {
                return false;
            }
        } else if (key == "gs") {
            if (!readNumberField(p, end, pl.gs, pl.hasGs)) {
                return false;
            }
        } else if (key == "track") {
            if (!readNumberField(p, end, pl.track, pl.hasTrack)) {
                return false;
            }
        } else if (key == "dst") {
            if (!readNumberField(p, end, pl.dst, pl.hasDst)) {
                return false;
            }
        } else if (key == "dir") {
            if (!readNumberField(p, end, pl.dir, pl.hasDir)) {
                return false;
            }
        } else if (!skipValue(p, end, 1)) {
            return false;
        }
        skipWs(p, end);
        if (p >= end) {
            return false;
        }
        if (*p == ',') {
            ++p;
            continue;
        }
        if (*p == '}') {
            ++p;
            return true;
        }
        return false;
    }
}

inline float normalize360(float deg) {
    deg = std::fmod(deg, 360.0f);
    if (deg < 0.0f) {
        deg += 360.0f;
    }
    return deg;
}

inline void geoDistanceBearing(float lat1, float lon1, float lat2, float lon2,
                               float& distNm, float& bearingDeg) {
    const float p1 = lat1 * kPi / 180.0f;
    const float p2 = lat2 * kPi / 180.0f;
    const float dp = (lat2 - lat1) * kPi / 180.0f;
    const float dl = (lon2 - lon1) * kPi / 180.0f;
    const float sd = std::sin(dp * 0.5f);
    const float sl = std::sin(dl * 0.5f);
    float a = sd * sd + std::cos(p1) * std::cos(p2) * sl * sl;
    if (a < 0.0f) {
        a = 0.0f;
    }
    if (a > 1.0f) {
        a = 1.0f;
    }
    distNm = 2.0f * kEarthRadiusNm * std::asin(std::sqrt(a));
    const float y = std::sin(dl) * std::cos(p2);
    const float x = std::cos(p1) * std::sin(p2) - std::sin(p1) * std::cos(p2) * std::cos(dl);
    float b = std::atan2(y, x) * 180.0f / kPi;
    if (b < 0.0f) {
        b += 360.0f;
    }
    bearingDeg = b;
}

inline void finalizePlane(Plane& pl, float centerLat, float centerLon) {
    float dist = 0.0f;
    float bearing = 0.0f;
    geoDistanceBearing(centerLat, centerLon, pl.lat, pl.lon, dist, bearing);
    if (!pl.hasDst || !std::isfinite(pl.dst) || pl.dst < 0.0f) {
        pl.dst = dist;
    }
    if (!pl.hasDir || !std::isfinite(pl.dir)) {
        pl.dir = bearing;
    }
    pl.dir = normalize360(pl.dir);
    if (pl.hasTrack) {
        if (std::isfinite(pl.track)) {
            pl.track = normalize360(pl.track);
        } else {
            pl.hasTrack = false;
        }
    }
    if (pl.hasGs && !std::isfinite(pl.gs)) {
        pl.hasGs = false;
    }
    if (pl.ground) {
        pl.hasAlt = false;
    } else if (pl.hasAlt && !std::isfinite(pl.altFt)) {
        pl.hasAlt = false;
    }
    pl.hasSquawk = !pl.squawk.empty();
}

}  

inline ParseStatus parse(const std::string& json, float centerLat, float centerLon,
                         float radiusNm, std::vector<Plane>& out, bool* hadEntries = nullptr) {
    (void)radiusNm;
    out.clear();
    out.reserve(kMaxPlanes);
    bool sawEntries = false;
    const char* p = json.data();
    const char* end = p + json.size();
    if (end - p >= 3 && static_cast<unsigned char>(p[0]) == 0xEF &&
        static_cast<unsigned char>(p[1]) == 0xBB && static_cast<unsigned char>(p[2]) == 0xBF) {
        p += 3;
    }
    detail::skipWs(p, end);
    if (p >= end || *p != '{') {
        return ParseStatus::Invalid;
    }
    ++p;
    bool sawAc = false;
    detail::skipWs(p, end);
    if (p < end && *p == '}') {
        return ParseStatus::Invalid;
    }
    for (;;) {
        detail::skipWs(p, end);
        std::string key;
        if (!detail::readString(p, end, &key)) {
            out.clear();
            return ParseStatus::Invalid;
        }
        detail::skipWs(p, end);
        if (p >= end || *p != ':') {
            out.clear();
            return ParseStatus::Invalid;
        }
        ++p;
        detail::skipWs(p, end);
        if (key == "ac" && p < end && *p == '[') {
            sawAc = true;
            ++p;
            detail::skipWs(p, end);
            if (p < end && *p == ']') {
                ++p;
            } else {
                for (;;) {
                    detail::skipWs(p, end);
                    if (p >= end) {
                        out.clear();
                        return ParseStatus::Invalid;
                    }
                    if (*p == '{') {
                        sawEntries = true;
                        Plane pl;
                        if (!detail::parsePlane(p, end, pl)) {
                            out.clear();
                            return ParseStatus::Invalid;
                        }
                        if (pl.hasLat && pl.hasLon && std::isfinite(pl.lat) &&
                            std::isfinite(pl.lon) && pl.lat >= -90.0f && pl.lat <= 90.0f &&
                            pl.lon >= -180.0f && pl.lon <= 180.0f) {
                            if (out.size() >= kMaxPlanes) {
                                out.clear();
                                return ParseStatus::TooMany;
                            }
                            detail::finalizePlane(pl, centerLat, centerLon);
                            out.push_back(std::move(pl));
                        }
                    } else if (!detail::skipValue(p, end, 1)) {
                        out.clear();
                        return ParseStatus::Invalid;
                    }
                    detail::skipWs(p, end);
                    if (p >= end) {
                        out.clear();
                        return ParseStatus::Invalid;
                    }
                    if (*p == ',') {
                        ++p;
                        continue;
                    }
                    if (*p == ']') {
                        ++p;
                        break;
                    }
                    out.clear();
                    return ParseStatus::Invalid;
                }
            }
        } else if (!detail::skipValue(p, end, 1)) {
            out.clear();
            return ParseStatus::Invalid;
        }
        detail::skipWs(p, end);
        if (p >= end) {
            out.clear();
            return ParseStatus::Invalid;
        }
        if (*p == ',') {
            ++p;
            continue;
        }
        if (*p == '}') {
            ++p;
            break;
        }
        out.clear();
        return ParseStatus::Invalid;
    }
    if (hadEntries != nullptr) {
        *hadEntries = sawEntries;
    }
    if (!sawAc) {
        out.clear();
        return ParseStatus::Invalid;
    }
    if (out.empty()) {
        return ParseStatus::Empty;
    }
    std::sort(out.begin(), out.end(), [](const Plane& a, const Plane& b) {
        return a.dst < b.dst;
    });
    return ParseStatus::Ok;
}

}  
}  
