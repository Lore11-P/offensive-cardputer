#include "orbit_store/Store.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include <dirent.h>
#include <esp_err.h>
#include <esp_littlefs.h>
#include <esp_log.h>
#include <esp_vfs_fat.h>
#include <sdmmc_cmd.h>
#include <sys/stat.h>
#include <unistd.h>

#include <driver/sdspi_host.h>
#include <driver/spi_common.h>

namespace orbit_store {
namespace {

constexpr const char* kTag = "store-sd";
constexpr int kPinCs = 12;
constexpr int kPinMosi = 14;
constexpr int kPinSck = 40;
constexpr int kPinMiso = 39;

bool s_mounted = false;
bool s_bus_ready = false;
uint8_t s_max_files = 0;
sdmmc_card_t* s_card = nullptr;

// esp_vfs_fat_sdspi_mount() removes its SPI device on every failure
// (sdspi_host_remove_device) but leaves SPI2 initialized. A retry must free the
// bus first, otherwise spi_bus_initialize() returns ESP_ERR_INVALID_STATE and
// every later mount fails until reboot.
bool busInit() {
    if (s_bus_ready) {
        return true;
    }
    spi_bus_config_t bus = {};
    bus.mosi_io_num = kPinMosi;
    bus.miso_io_num = kPinMiso;
    bus.sclk_io_num = kPinSck;
    bus.quadwp_io_num = -1;
    bus.quadhd_io_num = -1;
    bus.max_transfer_sz = 4000;
    if (spi_bus_initialize(SPI2_HOST, &bus, SPI_DMA_CH_AUTO) != ESP_OK) {
        ESP_LOGE(kTag, "SPI2 non inizializzabile");
        return false;
    }
    s_bus_ready = true;
    return true;
}

void freeBus() {
    if (s_bus_ready && spi_bus_free(SPI2_HOST) == ESP_OK) {
        s_bus_ready = false;
    }
}

esp_err_t mountOnce(uint8_t maxFiles, sdmmc_card_t** cardOut) {
    esp_vfs_fat_sdmmc_mount_config_t mount = {};
    mount.format_if_mount_failed = false;
    mount.max_files = maxFiles;
    mount.allocation_unit_size = 16 * 1024;

    sdmmc_host_t host = SDSPI_HOST_DEFAULT();
    host.slot = SPI2_HOST;

    sdspi_device_config_t slot = SDSPI_DEVICE_CONFIG_DEFAULT();
    slot.gpio_cs = static_cast<gpio_num_t>(kPinCs);
    slot.host_id = SPI2_HOST;

    return esp_vfs_fat_sdspi_mount("/sd", &host, &slot, &mount, cardOut);
}

}  // namespace

bool mountSd(uint8_t maxFiles) {
    if (maxFiles == 0) {
        maxFiles = 1;
    }
    if (s_mounted) {
        if (maxFiles <= s_max_files) {
            return true;
        }
        // A caller needs more file slots than this mount has: remount.
        unmountSd();
    }
    if (!busInit()) {
        return false;
    }
    sdmmc_card_t* card = nullptr;
    esp_err_t err = mountOnce(maxFiles, &card);
    if (err == ESP_ERR_NO_MEM && maxFiles > 1) {
        // The VFS context is one ff_memalloc of 8,832 + maxFiles * 4,136 B:
        // 33,648 B with 6 slots, 12,968 B with 1. 33,648 cannot fit the
        // 32,400 B block an 8bpp framebuffer leaves free, so retry smaller.
        ESP_LOGW(kTag, "VFS %u file non allocabile, riprovo con 1",
                 static_cast<unsigned>(maxFiles));
        freeBus();
        if (!busInit()) {
            return false;
        }
        maxFiles = 1;
        err = mountOnce(maxFiles, &card);
    }
    if (err != ESP_OK) {
        ESP_LOGE(kTag, "microSD non montata: %s", esp_err_to_name(err));
        freeBus();
        return false;
    }
    s_card = card;
    s_max_files = maxFiles;
    s_mounted = true;
    ESP_LOGI(kTag, "microSD montata (%u file)", static_cast<unsigned>(s_max_files));
    return true;
}

bool sdMounted() {
    return s_mounted;
}

bool unmountSd() {
    if (!s_mounted) {
        return false;
    }
    // Same order as the IDF sdspi example: unmount the card, then the bus.
    const esp_err_t err = esp_vfs_fat_sdcard_unmount("/sd", s_card);
    s_card = nullptr;
    s_max_files = 0;
    s_mounted = false;
    freeBus();
    if (err != ESP_OK) {
        ESP_LOGW(kTag, "microSD smontata con errore: %s", esp_err_to_name(err));
        return false;
    }
    ESP_LOGI(kTag, "microSD smontata");
    return true;
}

bool mountLittleFs() {
    static bool mounted = false;
    if (mounted) {
        return true;
    }
    esp_vfs_littlefs_conf_t conf = {};
    conf.base_path = "/littlefs";
    conf.partition_label = "spiffs";
    // Mai formattare in automatico: la LittleFS contiene i dati 2.x.
    // La vecchia immagine e' salvata in backup/2026-11-26-pre-idf/littlefs.bin.
    conf.format_if_mount_failed = false;
    conf.dont_mount = false;
    const esp_err_t err = esp_vfs_littlefs_register(&conf);
    if (err != ESP_OK) {
        ESP_LOGE(kTag, "LittleFS non montata: %s", esp_err_to_name(err));
        return false;
    }
    mkdir(kGamesDir, 0777);
    mounted = true;
    ESP_LOGI(kTag, "LittleFS montata");
    return true;
}

std::string gamePath(const std::string& id) {
    return std::string(kGamesDir) + "/" + id + ".wren";
}

bool gameInstalled(const GameInfo& game) {
    const std::string path = gamePath(game.id);
    struct stat st = {};
    if (stat(path.c_str(), &st) != 0) {
        return false;
    }
    return game.size == 0 || static_cast<uint32_t>(st.st_size) == game.size;
}

std::vector<std::string> installedGames() {
    std::vector<std::string> names;
    DIR* dir = opendir(kGamesDir);
    if (dir == nullptr) {
        return names;
    }
    for (dirent* entry = readdir(dir); entry != nullptr; entry = readdir(dir)) {
        const std::string name = entry->d_name;
        if (name.size() <= 5 || name.compare(name.size() - 5, 5, ".wren") != 0) {
            continue;
        }
        names.push_back(name);
    }
    closedir(dir);
    std::sort(names.begin(), names.end());
    return names;
}

}  // namespace orbit_store
