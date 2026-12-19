#include "orbit_audio/Audio.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <functional>
#include <new>
#include <string>
#include <vector>

#include <dirent.h>
#include <esp_log.h>
#include <sys/stat.h>

#include "Display.h"
#include "MenuManager.h"
#include "Navigation.h"
#include "Ui.h"
#include "orbit_compat.h"
#include "orbit_store/Store.h"
#include "AudioInternal.h"
#include "Navidrome.h"





namespace orbit_audio {
namespace {

constexpr const char* kTag = "orbit_audio";
constexpr int kMaxAlbums = 40;
constexpr int kMaxTracks = 150;
constexpr size_t kMaxDirEntries = 256;
constexpr int kCoverSide = 64;
constexpr size_t kCoverBytes = static_cast<size_t>(kCoverSide) * kCoverSide * 2;
constexpr uint32_t kPlayerTaskStack = 24 * 1024;  
constexpr UBaseType_t kPlayerTaskPriority = 5;

struct Entry {
    std::string name;
    bool dir = false;
};

struct Track {
    std::string name;
    std::string path;
    std::string title;
    std::string id;
    std::string suffix;
    std::string coverArt;
    int durationSec = 0;
};

struct Album {
    std::string name;
    std::string path;
    int count = 0;
    std::string coverArt;
};

volatile bool s_stopRequested = false;
volatile bool s_taskDone = false;
volatile bool s_taskOk = false;

struct PlayerTaskArgs {
    bool remote = false;
    std::string path;
    std::string songId;
    std::string suffix;
    uint32_t durationMsHint = 0;
    volatile bool* stop = nullptr;
};

int streamReadTrampoline(void* ctx, uint8_t* dst, size_t max) {
    return static_cast<NdStream*>(ctx)->read(dst, max);
}

void playerTask(void* arg) {
    PlayerTaskArgs* args = static_cast<PlayerTaskArgs*>(arg);
    if (args->remote) {
        NdStream stream;
        std::string error;
        bool ok = false;
        if (stream.open(args->songId, args->suffix, &error)) {
            ok = playStream(streamReadTrampoline, &stream, args->durationMsHint, args->stop);
        } else {
            internal::setError(error.empty() ? "Stream non disponibile." : error.c_str());
        }
        stream.close();
        s_taskOk = ok;
    } else {
        s_taskOk = playFile(args->path, args->stop);
    }
    delete args;
    s_taskDone = true;
    vTaskDelete(nullptr);
}

std::string joinPath(const std::string& base, const std::string& name) {
    if (base.empty() || base == "/") {
        return "/" + name;
    }
    if (base.back() == '/') {
        return base + name;
    }
    return base + "/" + name;
}

std::string lowerExtension(const std::string& name) {
    const size_t dot = name.find_last_of('.');
    if (dot == std::string::npos) {
        return "";
    }
    std::string ext = name.substr(dot + 1);
    for (char& c : ext) {
        if (c >= 'A' && c <= 'Z') {
            c = static_cast<char>(c - 'A' + 'a');
        }
    }
    return ext;
}

bool isAudioName(const std::string& name) {
    const std::string ext = lowerExtension(name);
    return ext == "mp3" || ext == "wav" || ext == "flac" || ext == "m4a" ||
           ext == "aac" || ext == "ogg" || ext == "opus";
}

bool isPlayableName(const std::string& name) {
    const std::string ext = lowerExtension(name);
    return ext == "mp3" || ext == "wav";
}

std::string asciiLabel(const std::string& text) {
    std::string out;
    out.reserve(text.size());
    for (size_t i = 0; i < text.size();) {
        const unsigned char c = static_cast<unsigned char>(text[i]);
        if (c < 0x80) {
            out.push_back(c >= 0x20 && c < 0x7F ? static_cast<char>(c) : '?');
            ++i;
            continue;
        }
        size_t length = 0;
        uint32_t cp = 0;
        if ((c & 0xE0) == 0xC0) {
            cp = c & 0x1F;
            length = 2;
        } else if ((c & 0xF0) == 0xE0) {
            cp = c & 0x0F;
            length = 3;
        } else if ((c & 0xF8) == 0xF0) {
            cp = c & 0x07;
            length = 4;
        }
        if (length == 0 || i + length > text.size()) {
            out.push_back('?');
            ++i;
            continue;
        }
        bool valid = true;
        for (size_t k = 1; k < length; ++k) {
            const unsigned char cc = static_cast<unsigned char>(text[i + k]);
            if ((cc & 0xC0) != 0x80) {
                valid = false;
                break;
            }
            cp = (cp << 6) | (cc & 0x3F);
        }
        i += length;
        if (!valid) {
            out.push_back('?');
        } else if (cp == 0x00C0 || cp == 0x00C1 || cp == 0x00C2 || cp == 0x00C3 ||
                   cp == 0x00C4 || cp == 0x00C5) {
            out.push_back('A');
        } else if (cp == 0x00E0 || cp == 0x00E1 || cp == 0x00E2 || cp == 0x00E3 ||
                   cp == 0x00E4 || cp == 0x00E5) {
            out.push_back('a');
        } else if (cp == 0x00C8 || cp == 0x00C9 || cp == 0x00CA || cp == 0x00CB) {
            out.push_back('E');
        } else if (cp == 0x00E8 || cp == 0x00E9 || cp == 0x00EA || cp == 0x00EB) {
            out.push_back('e');
        } else if (cp == 0x00CC || cp == 0x00CD || cp == 0x00CE || cp == 0x00CF) {
            out.push_back('I');
        } else if (cp == 0x00EC || cp == 0x00ED || cp == 0x00EE || cp == 0x00EF) {
            out.push_back('i');
        } else if (cp == 0x00D2 || cp == 0x00D3 || cp == 0x00D4 || cp == 0x00D5 ||
                   cp == 0x00D6 || cp == 0x00D8) {
            out.push_back('O');
        } else if (cp == 0x00F2 || cp == 0x00F3 || cp == 0x00F4 || cp == 0x00F5 ||
                   cp == 0x00F6 || cp == 0x00F8) {
            out.push_back('o');
        } else if (cp == 0x00D9 || cp == 0x00DA || cp == 0x00DB || cp == 0x00DC) {
            out.push_back('U');
        } else if (cp == 0x00F9 || cp == 0x00FA || cp == 0x00FB || cp == 0x00FC) {
            out.push_back('u');
        } else if (cp == 0x00C7) {
            out.push_back('C');
        } else if (cp == 0x00E7) {
            out.push_back('c');
        } else if (cp == 0x00D1) {
            out.push_back('N');
        } else if (cp == 0x00F1) {
            out.push_back('n');
        } else if (cp == 0x00DF) {
            out += "ss";
        } else if (cp == 0x2013 || cp == 0x2014) {
            out.push_back('-');
        } else if (cp == 0x2018 || cp == 0x2019) {
            out.push_back('\'');
        } else if (cp == 0x201C || cp == 0x201D) {
            out.push_back('"');
        } else {
            out.push_back('?');
        }
    }
    return out;
}

std::string displayName(const std::string& file) {
    const size_t dot = file.find_last_of('.');
    if (dot == std::string::npos || dot == 0) {
        return file;
    }
    return file.substr(0, dot);
}

std::string trackLabel(const Track& track) {
    return track.title.empty() ? displayName(track.name) : track.title;
}

std::string fit(const std::string& text, int maxWidth, uint8_t font = 2) {
    if (maxWidth <= 0) {
        return "";
    }
    if (display::textWidth(text, font) <= maxWidth) {
        return text;
    }
    std::string out = text;
    while (!out.empty() && display::textWidth(out + "~", font) > maxWidth) {
        out.pop_back();
    }
    return out.empty() ? "" : out + "~";
}

std::string formatTime(uint32_t seconds) {
    char buf[12];
    std::snprintf(buf, sizeof(buf), "%lu:%02lu", static_cast<unsigned long>(seconds / 60),
                  static_cast<unsigned long>(seconds % 60));
    return buf;
}

std::vector<Entry> listDir(const std::string& path) {
    std::vector<Entry> out;
    DIR* dir = opendir(path.c_str());
    if (dir == nullptr) {
        return out;
    }
    for (dirent* item = readdir(dir); item != nullptr; item = readdir(dir)) {
        const std::string name = item->d_name;
        if (name == "." || name == "..") {
            continue;
        }
        if (out.size() >= kMaxDirEntries) {
            break;
        }
        Entry entry;
        entry.name = name;
        entry.dir = item->d_type == DT_DIR;
        if (item->d_type == DT_UNKNOWN) {
            struct stat st = {};
            if (stat(joinPath(path, name).c_str(), &st) == 0) {
                entry.dir = S_ISDIR(st.st_mode);
            }
        }
        out.push_back(entry);
    }
    closedir(dir);
    std::sort(out.begin(), out.end(), [](const Entry& a, const Entry& b) {
        if (a.dir != b.dir) {
            return a.dir;
        }
        return a.name < b.name;
    });
    return out;
}

int countTracks(const std::string& folder) {
    int count = 0;
    for (const Entry& entry : listDir(folder)) {
        if (!entry.dir && isAudioName(entry.name)) {
            if (++count >= kMaxTracks) {
                break;
            }
        }
    }
    return count;
}

void scanRoot(const std::string& root, std::vector<Album>& albums,
              std::vector<Track>& loose) {
    for (const Entry& entry : listDir(root)) {
        if (entry.dir) {
            if (static_cast<int>(albums.size()) >= kMaxAlbums) {
                continue;
            }
            Album album;
            album.name = entry.name;
            album.path = joinPath(root, entry.name);
            album.count = countTracks(album.path);
            albums.push_back(album);
        } else if (isAudioName(entry.name) &&
                   static_cast<int>(loose.size()) < kMaxTracks) {
            Track track;
            track.name = entry.name;
            track.path = joinPath(root, entry.name);
            loose.push_back(track);
        }
    }
    ESP_LOGI(kTag, "libreria %s: %u album, %u brani sciolti", root.c_str(),
             static_cast<unsigned>(albums.size()), static_cast<unsigned>(loose.size()));
}

bool tryRoot(const char* root, std::vector<Album>& albums, std::vector<Track>& loose,
             std::string* chosen) {
    albums.clear();
    loose.clear();
    scanRoot(root, albums, loose);
    if (albums.empty() && loose.empty()) {
        return false;
    }
    *chosen = root;
    return true;
}

bool findLibrary(std::vector<Album>& albums, std::vector<Track>& loose,
                 std::string* root) {
    const bool haveSd = orbit_store::mountSd();
    if (haveSd) {
        static const char* kSdRoots[] = {"/sd/data/Music", "/sd/music", "/sd/Music"};
        for (const char* candidate : kSdRoots) {
            if (tryRoot(candidate, albums, loose, root)) {
                return true;
            }
        }
    }
    if (orbit_store::mountLittleFs() &&
        tryRoot("/littlefs/data/Music", albums, loose, root)) {
        return true;
    }
    return false;
}





uint8_t packRgb332(uint16_t px) {
    const uint8_t r5 = (px >> 11) & 0x1F;
    const uint8_t g6 = (px >> 5) & 0x3F;
    const uint8_t b5 = px & 0x1F;
    return static_cast<uint8_t>(((r5 >> 2) << 5) | ((g6 >> 3) << 2) | (b5 >> 3));
}

class Cover {
public:
    Cover() = default;
    ~Cover() {
        delete[] pixels_;
    }
    Cover(const Cover&) = delete;
    Cover& operator=(const Cover&) = delete;

    void load(const std::string& albumPath) {
        reset();
        FILE* file = std::fopen(joinPath(albumPath, "cover.cvr").c_str(), "rb");
        if (file == nullptr) {
            return;
        }
        if (std::fseek(file, 0, SEEK_END) != 0 || std::ftell(file) != static_cast<long>(kCoverBytes) ||
            std::fseek(file, 0, SEEK_SET) != 0) {
            std::fclose(file);
            return;
        }

        int side = kCoverSide;
        uint8_t* pixels = new (std::nothrow) uint8_t[kCoverSide * kCoverSide];
        if (pixels == nullptr) {
            side = kCoverSide / 2;
            pixels = new (std::nothrow) uint8_t[side * side];
        }
        if (pixels == nullptr) {
            std::fclose(file);
            return;
        }

        uint8_t row[kCoverSide * 2];
        bool ok = true;
        for (int y = 0; y < kCoverSide && ok; ++y) {
            if (std::fread(row, 1, sizeof(row), file) != sizeof(row)) {
                ok = false;
                break;
            }
            if (side == kCoverSide) {
                for (int x = 0; x < kCoverSide; ++x) {
                    pixels[y * kCoverSide + x] = packRgb332(static_cast<uint16_t>(
                        row[x * 2] | (row[x * 2 + 1] << 8)));
                }
            } else if ((y & 1) == 0) {
                for (int x = 0; x < kCoverSide; x += 2) {
                    pixels[(y / 2) * side + x / 2] = packRgb332(static_cast<uint16_t>(
                        row[x * 2] | (row[x * 2 + 1] << 8)));
                }
            }
        }
        std::fclose(file);
        if (!ok) {
            delete[] pixels;
            return;
        }
        pixels_ = pixels;
        side_ = side;
    }

    bool loadRemote(const std::string& coverArtId) {
        reset();
        if (coverArtId.empty()) {
            return false;
        }
        uint8_t* pixels = new (std::nothrow) uint8_t[kCoverSide * kCoverSide];
        if (pixels == nullptr) {
            return false;
        }
        std::string error;
        if (!navidromeCover(coverArtId, kCoverSide, pixels, &error)) {
            delete[] pixels;
            return false;
        }
        pixels_ = pixels;
        side_ = kCoverSide;
        return true;
    }

    bool ready() const {
        return pixels_ != nullptr;
    }
    int side() const {
        return side_;
    }
    const uint8_t* pixels() const {
        return pixels_;
    }

private:
    void reset() {
        delete[] pixels_;
        pixels_ = nullptr;
        side_ = kCoverSide;
    }

    uint8_t* pixels_ = nullptr;
    int side_ = kCoverSide;
};

void drawCover(const Cover& cover, int x, int y) {
    auto& d = display::g();
    if (cover.ready()) {
        const uint8_t* pixels = cover.pixels();
        const int side = cover.side();
        for (int row = 0; row < kCoverSide; ++row) {
            const int sy = row * side / kCoverSide;
            for (int col = 0; col < kCoverSide; ++col) {
                const int sx = col * side / kCoverSide;
                const uint8_t v = pixels[sy * side + sx];
                const uint16_t r = (v >> 5) & 0x07;
                const uint16_t g = (v >> 2) & 0x07;
                const uint16_t b = v & 0x03;
                const uint16_t color = static_cast<uint16_t>(
                    (((r << 2) | (r >> 1)) << 11) | (((g << 3) | g) << 5) |
                    ((b << 3) | (b << 1) | (b >> 1)));
                d.drawPixel(x + col, y + row, color);
            }
        }
        d.drawRect(x - 1, y - 1, kCoverSide + 2, kCoverSide + 2,
                   display::C(display::T_line));
        return;
    }
    d.fillRect(x, y, kCoverSide, kCoverSide, display::C(display::T_bg2));
    d.drawRect(x, y, kCoverSide, kCoverSide, display::C(display::T_line));
    d.drawRect(x + 2, y + 2, kCoverSide - 4, kCoverSide - 4,
               display::C(display::T_line2));
    display::drawOrbitIcon("music", x + kCoverSide / 2 - 12, y + 10, 24);
    display::text(x + 8, y + kCoverSide - 14, "NO COVER", display::C(display::T_dim), 0);
}

void drawVolume(int x, int y, int width) {
    constexpr int kSegments = 21;
    const int segW = std::max(3, width / kSegments);
    const int volume = orbit_audio::volume();
    for (int i = 0; i < kSegments; ++i) {
        const uint16_t color =
            i < volume ? display::C(i > 16 ? display::T_err : display::T_ok)
                       : display::C(display::T_bg3);
        display::g().fillRect(x + i * segW, y, segW - 2, 8, color);
    }
}

struct PlayerDrawState {
    bool valid = false;
    int index = -1;
    uint32_t duration = 0;
    int second = -1;
    int volume = -1;
    int paused = -1;
    int running = -1;
};

void drawPlayer(const Track& track, const Album& album, int index, int count,
                const Cover& cover, bool paused, PlayerDrawState& st) {
    const int colX = 8;
    const int coverX = display::width() - kCoverSide - 8;
    const int colW = coverX - colX - 8;
    const uint32_t total = orbit_audio::durationMs();
    const uint32_t current = orbit_audio::positionMs();
    const bool running = orbit_audio::active();
    const int curSec = static_cast<int>(current / 1000);
    const int vol = orbit_audio::volume();
    const bool direct = !display::framebufferActive();
    const char* statusText =
        paused ? "in pausa" : (running ? "in riproduzione" : "apertura...");
    const uint16_t statusColor = paused || !running ? display::C(display::T_dim)
                                                    : display::C(display::T_text);

    if (!direct || !st.valid || st.index != index || st.duration != total) {
        display::clear(display::C(display::T_bg));
        display::header("Musica", fit(asciiLabel(album.name), 100, 0));
        constexpr int kCoverY = 24;
        drawCover(cover, coverX, kCoverY);
        display::text(colX, 26, fit(asciiLabel(trackLabel(track)), colW, 2),
                      display::C(display::T_acc), 2);
        display::text(colX, 38, statusText, statusColor, 0);
        const float fraction =
            total > 0 ? std::min(1.0f, static_cast<float>(current) / static_cast<float>(total))
                      : 0.0f;
        display::progressBar(colX, 50, colW, 5, fraction, display::C(display::T_acc));
        display::text(colX, 58, formatTime(current / 1000), display::C(display::T_dim), 0);
        const std::string totalText = total > 0 ? formatTime(total / 1000) : "--:--";
        display::text(colX + colW - display::textWidth(totalText, 0), 58, totalText,
                      display::C(display::T_dim), 0);
        drawVolume(colX, 72, colW);
        char volText[24];
        std::snprintf(volText, sizeof(volText), "volume %d/21", vol);
        display::text(colX, 83, volText, display::C(display::T_dim), 0);
        char pos[24];
        std::snprintf(pos, sizeof(pos), "%d/%d", index + 1, count);
        display::text(colX + colW - display::textWidth(pos, 0), 83, pos,
                      display::C(display::T_dim), 0);
        display::footer("ENTER=pausa ,/=brano ;.=vol `");
        display::push();
        st.valid = true;
        st.index = index;
        st.duration = total;
        st.second = curSec;
        st.volume = vol;
        st.paused = paused ? 1 : 0;
        st.running = running ? 1 : 0;
        return;
    }

    auto& d = display::g();
    const uint16_t bg = display::C(display::T_bg);
    if (st.paused != (paused ? 1 : 0) || st.running != (running ? 1 : 0)) {
        d.fillRect(colX, 37, colW, 11, bg);
        display::text(colX, 38, statusText, statusColor, 0);
    }
    if (st.second != curSec) {
        const float fraction =
            total > 0 ? std::min(1.0f, static_cast<float>(current) / static_cast<float>(total))
                      : 0.0f;
        display::progressBar(colX, 50, colW, 5, fraction, display::C(display::T_acc));
        d.fillRect(colX, 57, 52, 10, bg);
        display::text(colX, 58, formatTime(current / 1000), display::C(display::T_dim), 0);
    }
    if (st.volume != vol) {
        d.fillRect(colX, 72, colW, 9, bg);
        drawVolume(colX, 72, colW);
        d.fillRect(colX, 82, 92, 10, bg);
        char volText[24];
        std::snprintf(volText, sizeof(volText), "volume %d/21", vol);
        display::text(colX, 83, volText, display::C(display::T_dim), 0);
    }
    display::push();
    st.second = curSec;
    st.volume = vol;
    st.paused = paused ? 1 : 0;
    st.running = running ? 1 : 0;
}


void setVolumeRelative(int delta) {
    orbit_audio::setVolume(orbit_audio::volume() + delta);
}

void runPlayer(const std::vector<Track>& tracks, const Album& album, int startIndex) {
    if (tracks.empty()) {
        return;
    }
    if (!begin()) {
        ui::message("Musica", {"!Audio non disponibile.", lastError()}, asciiLabel(album.name));
        return;
    }

    Cover cover;
    if (!album.path.empty()) {
        cover.load(album.path);
    }
    bool coverTried = false;
    bool fbReleased = false;
    PlayerDrawState drawState;

    int index = std::max(0, std::min(startIndex, static_cast<int>(tracks.size()) - 1));
    bool showError = false;
    bool decoderStuck = false;
    std::string errorTrack;
    std::string resolveDetail;
    navigation::waitRelease();

    for (;;) {
        const Track& track = tracks[index];
        ESP_LOGI(kTag, "riproduco %s", trackLabel(track).c_str());
        const bool remote = !track.id.empty();
        if (remote) {
            std::string wifiError;
            if (!orbit_store::ensureWifi(&wifiError)) {
                showError = true;
                errorTrack = asciiLabel(trackLabel(track));
                resolveDetail = wifiError.empty() ? "WiFi non connesso." : wifiError;
                break;
            }
            if (!fbReleased) {
                fbReleased = display::releaseFramebuffer();
            }
            if (!coverTried) {
                coverTried = true;
                const std::string coverId =
                    track.coverArt.empty() ? album.coverArt : track.coverArt;
                if (!coverId.empty()) {
                    cover.loadRemote(coverId);
                }
            }
        }

        setPaused(false);
        s_stopRequested = false;
        s_taskDone = false;
        s_taskOk = false;
        PlayerTaskArgs* args = new (std::nothrow) PlayerTaskArgs;
        if (args == nullptr) {
            ui::message("Musica", {"!Memoria insufficiente."}, asciiLabel(album.name));
            break;
        }
        args->remote = remote;
        args->path = track.path;
        args->songId = track.id;
        args->suffix = track.suffix;
        args->durationMsHint = track.durationSec > 0
                                   ? static_cast<uint32_t>(track.durationSec) * 1000u
                                   : 0u;
        args->stop = &s_stopRequested;
        if (xTaskCreate(playerTask, "orbit_play", kPlayerTaskStack, args,
                        kPlayerTaskPriority, nullptr) != pdPASS) {
            delete args;
            ui::message("Musica", {"!Task audio non creato."}, asciiLabel(album.name));
            break;
        }

        bool paused = false;
        bool started = false;
        int action = 0;
        uint32_t startedAt = millis();
        uint32_t lastDraw = 0;
        uint32_t nextVolume = 0;

        for (;;) {
            const navigation::EventData ev = navigation::poll();
            if (ev.type == navigation::Event::Back) {
                action = 2;
                break;
            }
            if (ev.type == navigation::Event::Select) {
                paused = !paused;
                setPaused(paused);
                lastDraw = 0;
            } else if (ev.type == navigation::Event::Up) {
                setVolumeRelative(1);
                nextVolume = millis() + 380;
                lastDraw = 0;
            } else if (ev.type == navigation::Event::Down) {
                setVolumeRelative(-1);
                nextVolume = millis() + 380;
                lastDraw = 0;
            } else if (ev.type == navigation::Event::Left) {
                action = -1;
                break;
            } else if (ev.type == navigation::Event::Right) {
                action = 1;
                break;
            }

            if (navigation::pressed(';') || navigation::pressed('.')) {
                if (nextVolume != 0 &&
                    static_cast<int32_t>(millis() - nextVolume) >= 0) {
                    setVolumeRelative(navigation::pressed(';') ? 1 : -1);
                    nextVolume = millis() + 110;
                    lastDraw = 0;
                }
            } else {
                nextVolume = 0;
            }

            if (active()) {
                started = true;
            }
            if (s_taskDone) {
                if (!s_taskOk) {
                    showError = true;
                    errorTrack = asciiLabel(trackLabel(track));
                } else {
                    action = 1;
                }
                break;
            }
            if (!started && !paused && millis() - startedAt > 8000) {
                ESP_LOGW(kTag, "timeout avvio %s", trackLabel(track).c_str());
                showError = true;
                errorTrack = asciiLabel(trackLabel(track));
                action = 2;
                break;
            }

            if (millis() - lastDraw > 250) {
                lastDraw = millis();
                drawPlayer(track, album, index, static_cast<int>(tracks.size()), cover,
                           paused, drawState);
            }
            delay(10);
        }

        if (action != 0) {
            s_stopRequested = true;
        }
        const uint32_t stopAt = millis();
        while (!s_taskDone && millis() - stopAt < 2000) {
            delay(10);
        }
        if (!s_taskDone) {
            ESP_LOGE(kTag, "il task audio non si e' fermato");
            decoderStuck = true;
            break;
        }

        if (showError) {
            break;
        }
        if (action == 2) {
            break;
        }

        const int count = static_cast<int>(tracks.size());
        index = action < 0 ? (index - 1 + count) % count : (index + 1) % count;
    }

    setPaused(false);
    if (!decoderStuck) {
        end();
    }
    if (fbReleased) {
        if (!display::restoreFramebuffer()) {
            orbit_store::wifiShutdownDriver();
            display::restoreFramebuffer();
        }
    }
    if (showError && !decoderStuck) {
        const std::string detail = resolveDetail.empty() ? std::string(lastError()) : resolveDetail;
        ui::message("Musica", {"!Riproduzione non riuscita.", detail, errorTrack},
                    asciiLabel(album.name));
    }
    if (decoderStuck) {
        ui::message("Musica", {"!Il decoder non risponde.", "Riavvia il dispositivo."},
                    asciiLabel(album.name));
    }
    navigation::waitRelease();
}

void openAlbum(const Album& album) {
    std::vector<Track> all;
    for (const Entry& entry : listDir(album.path)) {
        if (!entry.dir && isAudioName(entry.name) &&
            static_cast<int>(all.size()) < kMaxTracks) {
            Track track;
            track.name = entry.name;
            track.path = joinPath(album.path, entry.name);
            all.push_back(track);
        }
    }
    if (all.empty()) {
        ui::message("Musica", {"!Album vuoto.", asciiLabel(album.name)}, "Musica");
        return;
    }

    std::vector<Track> playable;
    std::vector<int> playableIndex(all.size(), -1);
    for (size_t i = 0; i < all.size(); ++i) {
        if (isPlayableName(all[i].name)) {
            playableIndex[i] = static_cast<int>(playable.size());
            playable.push_back(all[i]);
        }
    }

    MenuManager menu(asciiLabel(album.name), "Musica");
    for (size_t i = 0; i < all.size(); ++i) {
        const std::string label =
            fit(asciiLabel(displayName(all[i].name)), display::width() - 60, 2);
        const int playIndex = playableIndex[i];
        if (playIndex >= 0) {
            menu.addItem(label, "music",
                         [&playable, &album, playIndex] { runPlayer(playable, album, playIndex); });
        } else {
            const std::string name = asciiLabel(all[i].name);
            const std::string albumName = asciiLabel(album.name);
            menu.addItem(label, "file", [name, albumName] {
                ui::message("Musica",
                            {"!Formato non supportato.", name,
                             "Riproducibili: MP3 e WAV."},
                            albumName);
            });
        }
    }
    menu.setHint("ENTER=riproduci  `=album");
    menu.run(true);
}

void runMusic() {
    std::vector<Album> albums;
    std::vector<Track> loose;
    std::string root;
    if (!findLibrary(albums, loose, &root)) {
        ui::message("Musica",
                    {"!Nessuna libreria trovata.",
                     "Crea /data/Music/<Album> sulla SD.",
                     "Formati: MP3 e WAV."},
                    "Audio");
        return;
    }

    MenuManager menu("Musica", "Audio");
    for (size_t i = 0; i < albums.size(); ++i) {
        const std::string suffix = " (" + std::to_string(albums[i].count) + ")";
        const int nameWidth = display::width() - 60 - display::textWidth(suffix, 2);
        menu.addItem(fit(asciiLabel(albums[i].name), nameWidth, 2) + suffix, "folder",
                     [&albums, i] { openAlbum(albums[i]); }, albums[i].count > 0);
    }

    Album looseAlbum;
    looseAlbum.name = "Senza album";
    looseAlbum.path = root;
    looseAlbum.count = static_cast<int>(loose.size());
    if (!loose.empty()) {
        menu.addItem("Senza album (" + std::to_string(loose.size()) + ")", "music",
                     [&looseAlbum] { openAlbum(looseAlbum); });
    }

    menu.setHint("ENTER=album  `=indietro");
    menu.run(true);
}

constexpr uint16_t kRwBg = 0xEF1A;
constexpr uint16_t kRwCard = 0xFFDE;
constexpr uint16_t kRwInk = 0x18C3;
constexpr uint16_t kRwMuted = 0x6B2B;
constexpr uint16_t kRwHair = 0xDE98;
constexpr uint16_t kRwShadow = 0xCE36;
constexpr uint16_t kRwPlank = 0xF79C;
constexpr uint16_t kRwPlankHi = 0xFFDE;
constexpr uint16_t kRwPlankEdge = 0xCDF5;
constexpr uint16_t kRwVinyl = 0x18C3;
constexpr uint16_t kRwVinylHi = 0x2964;
constexpr uint16_t kRwVinylDeep = 0x10A2;
constexpr uint16_t kRwGroove = 0x20E3;
constexpr uint16_t kRwSpindle = 0xEF5B;
constexpr uint16_t kRwBrown = 0x8B8C;
constexpr uint16_t kRwGreen = 0x2CEC;
constexpr uint16_t kRwSand = 0xEF1A;
constexpr uint16_t kRwSpines[] = {0x1A3A, 0xB989, 0x10A3, 0xD609, 0x4B6F, 0x89C5,
                                   0x5928, 0x740B, 0xE447, 0x2232, 0x69EF, 0x3B6D};
constexpr size_t kRwSpineCount = sizeof(kRwSpines) / sizeof(kRwSpines[0]);

uint16_t spineColorFor(int index) {
    if (index < 0) {
        return kRwSpines[0];
    }
    return kRwSpines[static_cast<size_t>(index) % kRwSpineCount];
}

struct WallSlot {
    std::string id;
    uint8_t* pixels = nullptr;
    uint32_t stamp = 0;
};

class CoverCache {
public:
    ~CoverCache() {
        clear();
    }

    void clear() {
        for (WallSlot& slot : slots_) {
            delete[] slot.pixels;
            slot.pixels = nullptr;
            slot.id.clear();
            slot.stamp = 0;
        }
        stamp_ = 0;
    }

    const uint8_t* get(const std::string& id) {
        if (id.empty()) {
            return nullptr;
        }
        for (WallSlot& slot : slots_) {
            if (slot.pixels != nullptr && slot.id == id) {
                slot.stamp = ++stamp_;
                return slot.pixels;
            }
        }
        size_t victim = 0;
        for (size_t i = 0; i < kSlots; ++i) {
            if (slots_[i].pixels == nullptr) {
                victim = i;
                break;
            }
            if (slots_[i].stamp < slots_[victim].stamp) {
                victim = i;
            }
        }
        std::string wifiError;
        orbit_store::ensureWifi(&wifiError);
        uint8_t* pixels = new (std::nothrow) uint8_t[kCoverSide * kCoverSide];
        if (pixels == nullptr) {
            return nullptr;
        }
        std::string error;
        if (!navidromeCover(id, kCoverSide, pixels, &error)) {
            delete[] pixels;
            ESP_LOGW(kTag, "cover %s: %s", id.c_str(), error.c_str());
            return nullptr;
        }
        delete[] slots_[victim].pixels;
        slots_[victim].pixels = pixels;
        slots_[victim].id = id;
        slots_[victim].stamp = ++stamp_;
        return pixels;
    }

private:
    static constexpr size_t kSlots = 3;
    WallSlot slots_[kSlots];
    uint32_t stamp_ = 0;
};

void drawWallCover(const uint8_t* cover, int x, int y, int size, uint16_t fallback) {
    auto& d = display::g();
    if (cover != nullptr) {
        for (int row = 0; row < size; ++row) {
            const int sy = row * kCoverSide / size;
            for (int col = 0; col < size; ++col) {
                const int sx = col * kCoverSide / size;
                const uint8_t v = cover[sy * kCoverSide + sx];
                const uint16_t r = (v >> 5) & 0x07;
                const uint16_t g = (v >> 2) & 0x07;
                const uint16_t b = v & 0x03;
                const uint16_t color = static_cast<uint16_t>(
                    (((r << 2) | (r >> 1)) << 11) | (((g << 3) | g) << 5) |
                    ((b << 3) | (b << 1) | (b >> 1)));
                d.drawPixel(x + col, y + row, color);
            }
        }
        d.drawRect(x, y, size, size, kRwHair);
        return;
    }
    d.fillRect(x, y, size, size, fallback);
    for (int k = 0; k < 5; ++k) {
        d.fillRect(x + size * (8 + 12 * k) / 64, y + size * 20 / 64, size * 6 / 64,
                   size * 24 / 64, kRwBrown);
    }
    d.drawRect(x, y, size, size, kRwHair);
}

void drawAlbumWall(const std::vector<NdAlbum>& albums, int sel, const uint8_t* cover) {
    display::clear(kRwBg);
    auto& d = display::g();
    display::text(8, 2, "RECORD WALL", kRwInk, 2);
    d.fillRect(0, 15, display::width(), 1, kRwHair);
    char counter[24];
    std::snprintf(counter, sizeof(counter), "%02d/%02d", sel + 1,
                  static_cast<int>(albums.size()));
    display::text(140, 5, counter, kRwMuted, 0);
    d.fillCircle(180, 8, 2, kRwGreen);
    display::text(186, 4, "CONNESSO", kRwMuted, 0);

    d.fillCircle(128, 53, 31, kRwVinyl);
    d.drawCircle(128, 53, 26, kRwVinylHi);
    d.drawCircle(128, 53, 22, kRwGroove);
    d.fillCircle(120, 52, 31, kRwVinyl);
    d.drawCircle(120, 52, 26, kRwVinylHi);
    d.drawCircle(120, 52, 22, kRwGroove);

    const uint16_t albumColor = spineColorFor(sel);
    d.fillRect(82, 20, 64, 64, kRwShadow);
    drawWallCover(cover, 80, 18, kCoverSide, albumColor);

    d.fillRoundRect(54, 87, 136, 21, 4, kRwShadow);
    d.fillRoundRect(52, 84, 136, 21, 4, kRwCard);
    d.drawRoundRect(52, 84, 136, 21, 4, kRwHair);
    d.fillRect(59, 96, 2, 4, kRwMuted);
    d.fillRect(63, 93, 2, 7, kRwMuted);
    d.fillRect(67, 95, 2, 5, kRwMuted);
    const NdAlbum& album = albums[sel];
    display::text(74, 85, fit(asciiLabel(album.name), 108, 2), kRwInk, 2);
    display::text(74, 96, fit(asciiLabel(album.artist), 108, 0), kRwMuted, 0);

    constexpr int kSpines = 18;
    constexpr int kX[kSpines] = {36, 46, 55, 66, 76, 87, 97, 106, 116,
                                 125, 135, 144, 154, 164, 173, 183, 192, 202};
    constexpr int kW[kSpines] = {7, 6, 7, 6, 7, 7, 6, 7, 6, 7, 6, 7, 7, 6, 7, 6, 7, 6};
    constexpr int kH[kSpines] = {24, 20, 15, 14, 15, 14, 15, 14, 15,
                                 14, 15, 14, 15, 14, 15, 15, 22, 18};
    const uint16_t kCol[kSpines] = {kRwSpines[0], kRwSpines[1], kRwSpines[2], kRwSand,
                                    kRwSpines[4], kRwSpines[6], kRwSpines[5], kRwSpines[8],
                                    kRwSand,     kRwSpines[2], kRwSpines[3], kRwSpines[7],
                                    kRwSpines[11], kRwSpines[4], kRwSpines[5], kRwSpines[8],
                                    kRwSpines[9], kRwSpines[10]};
    const int albumCount = static_cast<int>(albums.size());
    int active = 0;
    if (albumCount > 1) {
        active = static_cast<int>(
            std::lround(static_cast<double>(sel) * 17.0 / static_cast<double>(albumCount - 1)));
        if (active < 0) {
            active = 0;
        }
        if (active > 17) {
            active = 17;
        }
    }
    for (int k = 0; k < kSpines; ++k) {
        if (k == active) {
            continue;
        }
        const int y = 120 - kH[k];
        d.fillRect(kX[k], y, kW[k], kH[k], kCol[k]);
        d.fillRect(kX[k] + kW[k], y + 1, 1, kH[k] - 1, kRwShadow);
        d.fillRect(kX[k], y, kW[k], 1, kRwPlankHi);
        if (kCol[k] == kRwSand) {
            d.drawRect(kX[k], y, kW[k], kH[k], kRwPlankEdge);
        }
    }
    const int yActive = 117 - kH[active];
    d.fillRect(kX[active], yActive, kW[active], kH[active], albumColor);
    d.drawRect(kX[active] - 1, 116 - kH[active], kW[active] + 2, kH[active] + 2, kRwInk);

    d.fillRoundRect(24, 120, 192, 5, 2, kRwPlank);
    d.fillRect(26, 121, 188, 1, kRwPlankHi);
    d.fillRect(26, 123, 188, 1, kRwPlankEdge);
    d.fillRect(28, 125, 184, 1, kRwPlankEdge);

    const std::string hint = fit("SU/GIU SCEGLI  INVIO APRI  ` ESCI", 232, 0);
    display::text((display::width() - display::textWidth(hint, 0)) / 2, 127, hint,
                  kRwMuted, 0);
    display::push();
}

void drawStatus(const std::string& title, const std::string& line) {
    display::clear(display::C(display::T_bg));
    display::header(title, "Navidrome");
    display::text(8, 42, fit(line, display::width() - 16, 2), display::C(display::T_text), 2);
    display::push();
}

void openNavidromeAlbum(const NdAlbum& album) {
    drawStatus("Navidrome", "Carico i brani...");
    std::vector<NdSong> songs;
    std::string error;
    if (!navidromeAlbumSongs(album.id, songs, &error)) {
        ui::message("Navidrome", {"!Album non disponibile.", error}, asciiLabel(album.name));
        return;
    }
    if (songs.empty()) {
        ui::message("Navidrome", {"!Album vuoto."}, asciiLabel(album.name));
        return;
    }

    std::vector<Track> tracks;
    tracks.reserve(songs.size());
    for (const NdSong& song : songs) {
        Track track;
        track.name = song.title;
        track.title = song.title;
        track.id = song.id;
        track.suffix = song.suffix;
        track.coverArt = song.coverArt;
        track.durationSec = song.duration;
        tracks.push_back(track);
    }
    const std::string albumName =
        album.artist.empty() ? album.name : album.artist + " - " + album.name;
    Album playerAlbum;
    playerAlbum.name = albumName;
    playerAlbum.count = static_cast<int>(tracks.size());
    playerAlbum.coverArt = album.coverArt;

    MenuManager menu(fit(asciiLabel(album.name), display::width() - 24, 2), "Navidrome");
    for (size_t i = 0; i < songs.size(); ++i) {
        std::string label = fit(asciiLabel(songs[i].title), display::width() - 78, 2);
        if (songs[i].duration > 0) {
            label += "  " + formatTime(static_cast<uint32_t>(songs[i].duration));
        }
        menu.addItem(label, "music", [&tracks, &playerAlbum, i] {
            runPlayer(tracks, playerAlbum, static_cast<int>(i));
        });
    }
    menu.setHint("ENTER=riproduci  `=indietro");
    menu.run(true);
}

struct NaviWifiGuard {
    ~NaviWifiGuard() {
        orbit_store::wifiShutdownDriver();
    }
};

void runNavidrome() {
    if (!navidromeConfigured()) {
        ui::message("Navidrome", {"!Server non configurato.", "Impostazioni -> Navidrome"},
                    "Audio");
        return;
    }
    drawStatus("Navidrome", "Connessione WiFi...");
    std::string error;
    if (!orbit_store::ensureWifi(&error)) {
        ui::message("Navidrome", {"!WiFi non connesso.", error}, "Audio");
        return;
    }
    NaviWifiGuard wifiGuard;
    drawStatus("Navidrome", "Contatto il server...");
    if (!navidromePing(&error)) {
        ui::message("Navidrome", {"!Connessione fallita.", error}, "Audio");
        return;
    }
    drawStatus("Navidrome", "Carico gli album...");
    std::vector<NdAlbum> albums;
    if (!navidromeAlbums(albums, &error)) {
        ui::message("Navidrome", {"!Album non disponibili.", error}, "Audio");
        return;
    }
    if (albums.empty()) {
        ui::message("Navidrome", {"Nessun album nella libreria."}, "Audio");
        return;
    }

    CoverCache covers;
    int sel = 0;
    bool leave = false;
    navigation::waitRelease();
    while (!leave) {
        drawAlbumWall(albums, sel, covers.get(albums[sel].coverArt));
        int nextSel = sel;
        bool openAlbum = false;
        for (;;) {
            const navigation::EventData ev = navigation::poll();
            const int albumCount = static_cast<int>(albums.size());
            if (ev.type == navigation::Event::Back) {
                leave = true;
                break;
            }
            if (ev.type == navigation::Event::Up || ev.type == navigation::Event::Left) {
                nextSel = (nextSel + albumCount - 1) % albumCount;
                drawAlbumWall(albums, nextSel, covers.get(albums[nextSel].coverArt));
            } else if (ev.type == navigation::Event::Down ||
                       ev.type == navigation::Event::Right) {
                nextSel = (nextSel + 1) % albumCount;
                drawAlbumWall(albums, nextSel, covers.get(albums[nextSel].coverArt));
            } else if (ev.type == navigation::Event::Select) {
                openAlbum = true;
                break;
            }
            delay(20);
        }
        if (leave) {
            break;
        }
        if (openAlbum) {
            sel = nextSel;
            covers.clear();
            openNavidromeAlbum(albums[sel]);
        }
    }
    navigation::waitRelease();
}

}  
void runMenu() {
    MenuManager menu("Audio", "Home");
    menu.addItem("Musica", "music", [] { runMusic(); });
    menu.addItem("Navidrome", "wifi", [] { runNavidrome(); });
    menu.setHint("ENTER=apri  `=indietro");
    menu.run(true);
}

}  
