#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace orbit_audio {

struct NdAlbum {
    std::string id;
    std::string name;
    std::string artist;
    std::string coverArt;
    int songCount = 0;
};

struct NdSong {
    std::string id;
    std::string title;
    std::string suffix;
    std::string coverArt;
    int duration = 0;
};

bool navidromeConfigured();
bool navidromePing(std::string* error);
bool navidromeAlbums(std::vector<NdAlbum>& out, std::string* error);
bool navidromeAlbumSongs(const std::string& albumId, std::vector<NdSong>& out,
                         std::string* error);
bool navidromeDownload(const std::string& songId, const std::string& suffix,
                       const std::string& destPath,
                       const std::function<void(size_t, size_t)>& progress,
                       std::string* error);

class NdStream {
public:
    NdStream();
    ~NdStream();
    NdStream(const NdStream&) = delete;
    NdStream& operator=(const NdStream&) = delete;
    bool open(const std::string& songId, const std::string& suffix, std::string* error);
    int read(uint8_t* dst, size_t max);
    void close();
private:
    void* client_ = nullptr;
    bool opened_ = false;
    bool firstRead_ = true;
    bool eof_ = false;
    bool failed_ = false;
};

bool navidromeCover(const std::string& coverArtId, int side, uint8_t* rgb332Out,
                    std::string* error);

}  
