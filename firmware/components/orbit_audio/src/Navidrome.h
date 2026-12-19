#pragma once

#include <cstddef>
#include <functional>
#include <string>
#include <vector>

namespace orbit_audio {

struct NdAlbum {
    std::string id;
    std::string name;
    std::string artist;
    int songCount = 0;
};

struct NdSong {
    std::string id;
    std::string title;
    std::string suffix;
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

}  
