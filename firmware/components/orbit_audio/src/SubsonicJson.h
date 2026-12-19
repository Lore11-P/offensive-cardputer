#pragma once

#include <cstddef>
#include <cstdlib>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

#include "Navidrome.h"

namespace orbit_audio {
namespace subsonic {

constexpr size_t kMaxAlbums = 30;

inline void setError(std::string* error, const std::string& text) {
    if (error != nullptr) {
        *error = text;
    }
}

inline void skipWs(const char*& p, const char* end) {
    while (p < end && (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r')) {
        ++p;
    }
}

inline int hexDigit(char c) {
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

inline void appendUtf8(std::string* out, unsigned cp) {
    if (out == nullptr) {
        return;
    }
    if (cp < 0x80) {
        out->push_back(static_cast<char>(cp));
    } else if (cp < 0x800) {
        out->push_back(static_cast<char>(0xC0 | (cp >> 6)));
        out->push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else if (cp < 0x10000) {
        out->push_back(static_cast<char>(0xE0 | (cp >> 12)));
        out->push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out->push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else {
        out->push_back(static_cast<char>(0xF0 | (cp >> 18)));
        out->push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
        out->push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out->push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    }
}

inline bool parseString(const char*& p, const char* end, std::string* out) {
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
        switch (esc) {
            case '"':
            case '\\':
            case '/':
                if (out != nullptr) {
                    out->push_back(esc);
                }
                break;
            case 'b':
                if (out != nullptr) {
                    out->push_back('\b');
                }
                break;
            case 'f':
                if (out != nullptr) {
                    out->push_back('\f');
                }
                break;
            case 'n':
                if (out != nullptr) {
                    out->push_back('\n');
                }
                break;
            case 'r':
                if (out != nullptr) {
                    out->push_back('\r');
                }
                break;
            case 't':
                if (out != nullptr) {
                    out->push_back('\t');
                }
                break;
            case 'u': {
                if (end - p < 4) {
                    return false;
                }
                unsigned cp = 0;
                for (int i = 0; i < 4; ++i) {
                    const int h = hexDigit(*p++);
                    if (h < 0) {
                        return false;
                    }
                    cp = (cp << 4) | static_cast<unsigned>(h);
                }
                if (cp >= 0xD800 && cp <= 0xDBFF) {
                    if (end - p >= 6 && p[0] == '\\' && p[1] == 'u') {
                        unsigned low = 0;
                        bool ok = true;
                        for (int i = 0; i < 4; ++i) {
                            const int h = hexDigit(p[2 + i]);
                            if (h < 0) {
                                ok = false;
                                break;
                            }
                            low = (low << 4) | static_cast<unsigned>(h);
                        }
                        if (ok && low >= 0xDC00 && low <= 0xDFFF) {
                            p += 6;
                            cp = 0x10000 + ((cp - 0xD800) << 10) + (low - 0xDC00);
                        } else {
                            cp = 0xFFFD;
                        }
                    } else {
                        cp = 0xFFFD;
                    }
                } else if (cp >= 0xDC00 && cp <= 0xDFFF) {
                    cp = 0xFFFD;
                }
                appendUtf8(out, cp);
                break;
            }
            default:
                return false;
        }
    }
    return false;
}

inline bool parseNumber(const char*& p, const char* end, double& out) {
    const char* start = p;
    if (p < end && *p == '-') {
        ++p;
    }
    if (p >= end) {
        return false;
    }
    if (*p == '0') {
        ++p;
    } else if (*p >= '1' && *p <= '9') {
        ++p;
        while (p < end && *p >= '0' && *p <= '9') {
            ++p;
        }
    } else {
        return false;
    }
    if (p < end && *p == '.') {
        ++p;
        if (p >= end || *p < '0' || *p > '9') {
            return false;
        }
        while (p < end && *p >= '0' && *p <= '9') {
            ++p;
        }
    }
    if (p < end && (*p == 'e' || *p == 'E')) {
        ++p;
        if (p < end && (*p == '+' || *p == '-')) {
            ++p;
        }
        if (p >= end || *p < '0' || *p > '9') {
            return false;
        }
        while (p < end && *p >= '0' && *p <= '9') {
            ++p;
        }
    }
    const size_t len = static_cast<size_t>(p - start);
    char tmp[64];
    if (len == 0 || len >= sizeof(tmp)) {
        return false;
    }
    std::memcpy(tmp, start, len);
    tmp[len] = '\0';
    out = std::strtod(tmp, nullptr);
    return true;
}

inline bool parseLiteral(const char*& p, const char* end) {
    if (end - p >= 4 && std::memcmp(p, "true", 4) == 0) {
        p += 4;
        return true;
    }
    if (end - p >= 5 && std::memcmp(p, "false", 5) == 0) {
        p += 5;
        return true;
    }
    if (end - p >= 4 && std::memcmp(p, "null", 4) == 0) {
        p += 4;
        return true;
    }
    return false;
}

inline bool skipValue(const char*& p, const char* end, int depth) {
    if (depth > 32) {
        return false;
    }
    skipWs(p, end);
    if (p >= end) {
        return false;
    }
    if (*p == '"') {
        return parseString(p, end, nullptr);
    }
    if (*p == '{') {
        ++p;
        skipWs(p, end);
        if (p < end && *p == '}') {
            ++p;
            return true;
        }
        for (;;) {
            skipWs(p, end);
            if (!parseString(p, end, nullptr)) {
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
    if (*p == '[') {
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
    if (*p == '-' || (*p >= '0' && *p <= '9')) {
        double ignored = 0.0;
        return parseNumber(p, end, ignored);
    }
    return parseLiteral(p, end);
}

template <typename F>
inline bool parseObject(const char*& p, const char* end, F&& handler) {
    skipWs(p, end);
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
        if (!parseString(p, end, &key)) {
            return false;
        }
        skipWs(p, end);
        if (p >= end || *p != ':') {
            return false;
        }
        ++p;
        skipWs(p, end);
        if (!handler(key, p)) {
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

template <typename F>
inline bool parseArray(const char*& p, const char* end, F&& onElem) {
    skipWs(p, end);
    if (p >= end || *p != '[') {
        return false;
    }
    ++p;
    skipWs(p, end);
    if (p < end && *p == ']') {
        ++p;
        return true;
    }
    for (;;) {
        skipWs(p, end);
        if (!onElem(p)) {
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

template <typename Extra>
inline bool parseEnvelope(const char* data, size_t size, std::string* error, Extra&& extra) {
    const char* p = data;
    const char* end = p + size;
    if (size >= 3 && static_cast<unsigned char>(p[0]) == 0xEF &&
        static_cast<unsigned char>(p[1]) == 0xBB && static_cast<unsigned char>(p[2]) == 0xBF) {
        p += 3;
    }
    bool sawEnvelope = false;
    std::string status;
    std::string serverMessage;
    const bool rootOk = parseObject(p, end, [&](const std::string& key, const char*& q) -> bool {
        if (key != "subsonic-response") {
            return skipValue(q, end, 1);
        }
        sawEnvelope = true;
        return parseObject(q, end, [&](const std::string& k, const char*& r) -> bool {
            if (k == "status") {
                return parseString(r, end, &status);
            }
            if (k == "error") {
                return parseObject(r, end, [&](const std::string& ek, const char*& s) -> bool {
                    if (ek == "message") {
                        return parseString(s, end, &serverMessage);
                    }
                    return skipValue(s, end, 2);
                });
            }
            return extra(k, r, end);
        });
    });
    if (!rootOk) {
        setError(error, "Risposta JSON non valida.");
        return false;
    }
    if (!sawEnvelope || status.empty()) {
        setError(error, "Risposta non Subsonic.");
        return false;
    }
    if (status != "ok") {
        setError(error, serverMessage.empty() ? "Richiesta rifiutata dal server." : serverMessage);
        return false;
    }
    return true;
}

inline bool parsePing(const char* data, size_t size, std::string* error) {
    return parseEnvelope(data, size, error, [](const std::string&, const char*& q, const char* end) {
        return skipValue(q, end, 1);
    });
}

inline bool parseAlbums(const char* data, size_t size, std::vector<NdAlbum>& out,
                        std::string* error) {
    std::vector<NdAlbum> parsed;
    const bool ok =
        parseEnvelope(data, size, error,
                      [&](const std::string& k, const char*& r, const char* end) -> bool {
                          if (k != "albumList2") {
                              return skipValue(r, end, 1);
                          }
                          return parseObject(r, end, [&](const std::string& k2,
                                                         const char*& s) -> bool {
                              if (k2 != "album") {
                                  return skipValue(s, end, 2);
                              }
                              return parseArray(s, end, [&](const char*& e) -> bool {
                                  NdAlbum album;
                                  const bool itemOk = parseObject(
                                      e, end, [&](const std::string& f, const char*& v) -> bool {
                                          if (f == "id") {
                                              return parseString(v, end, &album.id);
                                          }
                                          if (f == "name") {
                                              return parseString(v, end, &album.name);
                                          }
                                          if (f == "artist") {
                                              return parseString(v, end, &album.artist);
                                          }
                                          if (f == "coverArt") {
                                              if (v < end && *v == '"') {
                                                  return parseString(v, end, &album.coverArt);
                                              }
                                              return skipValue(v, end, 3);
                                          }
                                          if (f == "songCount") {
                                              double number = 0.0;
                                              if (!parseNumber(v, end, number)) {
                                                  return false;
                                              }
                                              album.songCount = static_cast<int>(number);
                                              return true;
                                          }
                                          return skipValue(v, end, 3);
                                      });
                                  if (!itemOk) {
                                      return false;
                                  }
                                  if (!album.id.empty() && !album.name.empty() &&
                                      parsed.size() < kMaxAlbums) {
                                      parsed.push_back(std::move(album));
                                  }
                                  return true;
                              });
                          });
                      });
    if (!ok) {
        return false;
    }
    out = std::move(parsed);
    return true;
}

inline bool parseAlbumSongs(const char* data, size_t size, std::vector<NdSong>& out,
                            std::string* error) {
    std::vector<NdSong> parsed;
    const bool ok =
        parseEnvelope(data, size, error,
                      [&](const std::string& k, const char*& r, const char* end) -> bool {
                          if (k != "album") {
                              return skipValue(r, end, 1);
                          }
                          return parseObject(r, end, [&](const std::string& k2,
                                                         const char*& s) -> bool {
                              if (k2 != "song") {
                                  return skipValue(s, end, 2);
                              }
                              return parseArray(s, end, [&](const char*& e) -> bool {
                                  NdSong song;
                                  const bool itemOk = parseObject(
                                      e, end, [&](const std::string& f, const char*& v) -> bool {
                                          if (f == "id") {
                                              return parseString(v, end, &song.id);
                                          }
                                          if (f == "title") {
                                              return parseString(v, end, &song.title);
                                          }
                                          if (f == "suffix") {
                                              return parseString(v, end, &song.suffix);
                                          }
                                          if (f == "coverArt") {
                                              if (v < end && *v == '"') {
                                                  return parseString(v, end, &song.coverArt);
                                              }
                                              return skipValue(v, end, 3);
                                          }
                                          if (f == "duration") {
                                              double number = 0.0;
                                              if (!parseNumber(v, end, number)) {
                                                  return false;
                                              }
                                              song.duration = static_cast<int>(number);
                                              return true;
                                          }
                                          return skipValue(v, end, 3);
                                      });
                                  if (!itemOk) {
                                      return false;
                                  }
                                  if (!song.id.empty()) {
                                      if (song.title.empty()) {
                                          song.title = "Senza titolo";
                                      }
                                      parsed.push_back(std::move(song));
                                  }
                                  return true;
                              });
                          });
                      });
    if (!ok) {
        return false;
    }
    out = std::move(parsed);
    return true;
}

}  
}  
