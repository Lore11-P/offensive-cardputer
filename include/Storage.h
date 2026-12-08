#pragma once

#include <FS.h>
#include <string>
#include <vector>




namespace storage {

struct Entry {
    std::string name;
    bool isDir = false;
    
    
    bool onSd = false;
    size_t size = 0;
};

bool begin();
bool hasLittleFS();
bool hasSD();




bool remountSD();



File openRead(const std::string& path, bool preferSD = false);
bool exists(const std::string& path, bool preferSD = false);



bool existsOn(const std::string& path, bool onSd);
bool removeFileOn(const std::string& path, bool onSd);


constexpr size_t kListMax = 256;





std::vector<std::string> list(const std::string& path, bool dirsOnly,
                              bool preferSD = false,
                              size_t maxEntries = 0,
                              bool* truncated = nullptr);


std::vector<Entry> listEntries(const std::string& path, bool preferSD = true,
                               size_t maxEntries = 0,
                               bool* truncated = nullptr);




bool readText(const std::string& path, std::string& out, size_t maxBytes = 16384,
              bool preferSD = false);


File openWrite(const std::string& path, bool preferSD = true);


bool writeText(const std::string& path, const std::string& data, bool preferSD = true);
bool removeFile(const std::string& path, bool preferSD = true);
bool mkdir(const std::string& path, bool preferSD = true);
size_t fileSize(const std::string& path, bool preferSD = false);


const char* lastBackend();

}  
