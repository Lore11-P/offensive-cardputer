#include "orbit_bitchat/BitchatImage.h"

#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include <sys/stat.h>
#include <unistd.h>

#include <esp_heap_caps.h>
#include <esp_log.h>

#include "Display.h"
#include "Navigation.h"
#include "freertos/FreeRTOS.h"
#include "orbit_compat.h"
#include "orbit_store/Store.h"
#include "JPEGDEC.h"

namespace orbit_bitchat {
namespace {

constexpr char kTag[] = "orbit_bitchat-img";
constexpr uint32_t kFragmentTimeoutMs = 15000;
constexpr char kPhotoDir[] = "/sd/photos";


constexpr char kTempPath[] = "/sd/photos/.photo.part";





constexpr uint16_t kSlotBytes = 512;
constexpr uint16_t kFragmentHeader = 13;
constexpr uint16_t kMaxSlots = static_cast<uint16_t>(kMaxFileBytes / kSlotBytes);


constexpr size_t kParkMax = 600;

uint16_t be16(const uint8_t* p) {
    return static_cast<uint16_t>((static_cast<uint16_t>(p[0]) << 8) | p[1]);
}
uint32_t be32(const uint8_t* p) {
    return (static_cast<uint32_t>(p[0]) << 24) | (static_cast<uint32_t>(p[1]) << 16) |
           (static_cast<uint32_t>(p[2]) << 8) | p[3];
}

struct View {
    int x0;
    int y0;
};
View g_view;





uint8_t* g_slots = nullptr;
uint16_t g_slotTotal = 0;
uint16_t g_slotGot = 0;
uint16_t g_slotLen[kMaxSlots] = {};
uint8_t g_xferId[8] = {};
uint32_t g_lastMs = 0;
bool g_active = false;
bool g_fileReady = false;
bool g_saving = false;
uint8_t g_saveId[8] = {};
uint8_t g_lost = 0;


uint16_t g_expanded = 0;






uint8_t g_park[kParkMax];
uint16_t g_parkLen = 0;
bool g_parkUsed = false;

portMUX_TYPE g_xferLock = portMUX_INITIALIZER_UNLOCKED;

constexpr uint8_t kLostNone = 0;
constexpr uint8_t kLostIncomplete = 1;
constexpr uint8_t kLostMemory = 2;
constexpr uint8_t kLostBusy = 3;
constexpr uint8_t kLostFrame = 4;

void logHeap(const char* step) {
    ESP_LOGI(kTag, "%s free=%u largest=%u fb=%u", step,
             static_cast<unsigned>(esp_get_free_heap_size()),
             static_cast<unsigned>(heap_caps_get_largest_free_block(MALLOC_CAP_8BIT)),
             static_cast<unsigned>(display::framebufferBytes()));
}



void setLostLocked(uint8_t reason) {
    if (g_lost == kLostNone) {
        g_lost = reason;
    }
}

void noteLost(uint8_t reason) {
    portENTER_CRITICAL(&g_xferLock);
    setLostLocked(reason);
    portEXIT_CRITICAL(&g_xferLock);
}



uint8_t* clearLocked() {
    uint8_t* old = g_slots;
    g_slots = nullptr;
    g_slotTotal = 0;
    g_slotGot = 0;
    std::memset(g_slotLen, 0, sizeof(g_slotLen));
    std::memset(g_xferId, 0, sizeof(g_xferId));
    g_active = false;
    g_fileReady = false;
    return old;
}


void beginLocked(uint8_t* buffer, uint16_t total) {
    g_slots = buffer;
    g_slotTotal = total;
    g_slotGot = 0;
    std::memset(g_slotLen, 0, sizeof(g_slotLen));
    g_active = true;
    g_fileReady = false;
    g_expanded = 0;
}



bool storeLocked(uint16_t index, const uint8_t* payload, size_t len) {
    if (g_slots == nullptr || index >= g_slotTotal || len <= kFragmentHeader ||
        len > kSlotBytes) {
        return false;
    }
    std::memcpy(g_slots + static_cast<size_t>(index) * kSlotBytes, payload, len);
    if (g_slotLen[index] == 0) {
        ++g_slotGot;
    }
    g_slotLen[index] = static_cast<uint16_t>(len);
    if (g_slotGot == g_slotTotal) {
        g_fileReady = true;
    }
    return true;
}





bool storeFragment(const uint8_t* payload, size_t len, bool mayUnmountSd) {
    if (payload == nullptr || len <= kFragmentHeader || len > kSlotBytes) {
        return false;
    }
    const uint16_t index = be16(payload + 8);
    const uint16_t total = be16(payload + 10);
    if (total == 0 || index >= total) {
        return false;
    }
    if (total > kMaxSlots) {
        
        
        ESP_LOGW(kTag, "transfer too large: %u frammenti", static_cast<unsigned>(total));
        noteLost(kLostMemory);
        return false;
    }
    uint8_t id[8];
    std::memcpy(id, payload, 8);
    const uint32_t now = millis();

    
    
    
    bool mayStart = false;
    portENTER_CRITICAL(&g_xferLock);
    if (g_saving) {
        if (std::memcmp(g_saveId, id, sizeof(id)) != 0) {
            setLostLocked(kLostBusy);
        }
        portEXIT_CRITICAL(&g_xferLock);
        return false;  
    }
    if (!g_active) {
        mayStart = true;
    } else if (std::memcmp(g_xferId, id, sizeof(id)) == 0) {
        
    } else if (index == 0 && !g_fileReady) {
        
        
        mayStart = true;
    } else {
        portEXIT_CRITICAL(&g_xferLock);
        return false;  
    }
    portEXIT_CRITICAL(&g_xferLock);

    uint8_t* fresh = nullptr;
    if (mayStart) {
        const size_t bytes = static_cast<size_t>(total) * kSlotBytes;
        fresh = static_cast<uint8_t*>(std::malloc(bytes));
        if (fresh == nullptr && mayUnmountSd && orbit_store::unmountSd()) {
            
            
            ESP_LOGW(kTag, "SD smontata per fare spazio al frame");
            fresh = static_cast<uint8_t*>(std::malloc(bytes));
        }
        if (fresh == nullptr) {
            ESP_LOGE(kTag, "no memory for %u slot (free=%u largest=%u)",
                     static_cast<unsigned>(total),
                     static_cast<unsigned>(esp_get_free_heap_size()),
                     static_cast<unsigned>(heap_caps_get_largest_free_block(MALLOC_CAP_8BIT)));
            noteLost(kLostMemory);
            return false;
        }
    }

    uint8_t* stale = nullptr;
    bool stored = false;
    bool started = false;
    bool completed = false;
    uint16_t got = 0;
    portENTER_CRITICAL(&g_xferLock);
    const bool live = g_active && !g_saving &&
                      std::memcmp(g_xferId, id, sizeof(id)) == 0;
    if (g_saving || g_fileReady) {
        
        
        const uint8_t* owner = g_saving ? g_saveId : g_xferId;
        if (std::memcmp(owner, id, sizeof(id)) != 0) {
            setLostLocked(kLostBusy);
        }
    } else if (live) {
        if (g_slotTotal == total) {
            const bool wasReady = g_fileReady;
            stored = storeLocked(index, payload, len);
            completed = !wasReady && g_fileReady;
            got = g_slotGot;
        }
    } else if (fresh != nullptr) {
        if (g_active) {
            stale = clearLocked();  
            g_lost = kLostNone;
        }
        beginLocked(fresh, total);
        std::memcpy(g_xferId, id, sizeof(g_xferId));
        fresh = nullptr;  
        started = true;
        stored = storeLocked(index, payload, len);
        completed = g_fileReady;
        got = g_slotGot;
    }
    if (stored || started) {
        g_lastMs = now;
    }
    portEXIT_CRITICAL(&g_xferLock);
    std::free(fresh);
    std::free(stale);
    if (started) {
        
        
        ESP_LOGI(kTag, "start: %u frammenti, slot %u, cap %u (free=%u largest=%u)",
                 static_cast<unsigned>(total), static_cast<unsigned>(kSlotBytes),
                 static_cast<unsigned>(static_cast<size_t>(total) * kSlotBytes),
                 static_cast<unsigned>(esp_get_free_heap_size()),
                 static_cast<unsigned>(heap_caps_get_largest_free_block(MALLOC_CAP_8BIT)));
    }
    if (completed) {
        ESP_LOGI(kTag, "complete: %u/%u frammenti", static_cast<unsigned>(got),
                 static_cast<unsigned>(total));
    }
    return stored;
}





int drawBlock(JPEGDRAW* draw) {
    if (draw == nullptr || draw->pPixels == nullptr || draw->iWidth <= 0) {
        return 0;
    }
    const int used = draw->iWidthUsed > 0 ? draw->iWidthUsed : draw->iWidth;
    int x = g_view.x0 + draw->x;
    int skip = 0;
    if (x < 0) {
        skip = -x;
        x = 0;
    }
    int width = used - skip;
    if (width > display::width() - x) {
        width = display::width() - x;
    }
    if (width <= 0) {
        return 1;
    }
    for (int row = 0; row < draw->iHeight; ++row) {
        const int y = g_view.y0 + draw->y + row;
        if (y < 0 || y >= display::height()) {
            continue;
        }
        display::g().pushImage(x, y, width, 1,
                               draw->pPixels + row * draw->iWidth + skip);
    }
    return 1;
}



int32_t readFile(JPEGFILE* file, uint8_t* buffer, int32_t len) {
    if (file == nullptr || file->fHandle == nullptr || len <= 0) {
        return 0;
    }
    int32_t read = len;
    if (file->iSize - file->iPos < read) {
        read = file->iSize - file->iPos;
    }
    if (read <= 0) {
        return 0;
    }
    const size_t got =
        std::fread(buffer, 1, static_cast<size_t>(read), static_cast<FILE*>(file->fHandle));
    file->iPos += static_cast<int32_t>(got);
    return static_cast<int32_t>(got);
}

int32_t seekFile(JPEGFILE* file, int32_t position) {
    if (file == nullptr || file->fHandle == nullptr) {
        return 0;
    }
    if (position < 0) {
        position = 0;
    } else if (position >= file->iSize) {
        position = file->iSize - 1;
    }
    file->iPos = position;
    std::fseek(static_cast<FILE*>(file->fHandle), position, SEEK_SET);
    return position;
}

void closeFile(void* handle) {
    if (handle != nullptr) {
        std::fclose(static_cast<FILE*>(handle));
    }
}








int chooseShift(JPEGDEC* jpeg) {
    const int srcW = jpeg->getWidth();
    const int srcH = jpeg->getHeight();
    if (srcW <= 0 || srcH <= 0) {
        return -1;
    }
    const bool progressive = jpeg->getJPEGType() == JPEG_MODE_PROGRESSIVE;
    int best = -1;
    for (int shift = 0; shift < 4; ++shift) {
        if (progressive && (shift == 0 || shift == 2)) {
            continue;  
        }
        if ((srcH >> shift) < display::height()) {
            continue;  
        }
        best = shift;
    }
    if (best < 0) {
        for (int shift = 0; shift < 4; ++shift) {
            if (progressive && (shift == 0 || shift == 2)) {
                continue;
            }
            if ((srcW >> shift) <= display::width() &&
                (srcH >> shift) <= display::height()) {
                best = shift;
                break;
            }
        }
    }
    if (best < 0) {
        best = progressive ? 1 : 3;
    }
    return best;
}



bool showStreamed(JPEGDEC* jpeg, uint32_t autoCloseMs) {
    const int shift = chooseShift(jpeg);
    if (shift < 0) {
        jpeg->close();
        return false;
    }
    const bool progressive = jpeg->getJPEGType() == JPEG_MODE_PROGRESSIVE;
    const int outW = jpeg->getWidth() >> shift;
    const int outH = jpeg->getHeight() >> shift;
    const int options = shift == 0 ? 0 : (1 << shift);
    
    
    g_view.x0 = (display::width() - outW) / 2;
    g_view.y0 = (display::height() - outH) / 2;
    jpeg->setPixelType(RGB565_LITTLE_ENDIAN);
    display::clear(display::kBlack);
    const bool ok = jpeg->decode(0, 0, options) == 1;
    jpeg->close();
    if (!ok) {
        return false;
    }
    ESP_LOGI(kTag, "view %dx%d shift=%d (%s)", outW, outH, shift,
             progressive ? "progressive" : "baseline");

    display::push();
    display::footer("OK: torna", "");
    display::push();
    const uint32_t startedMs = millis();
    for (;;) {
        navigation::update();
        const navigation::EventData event = navigation::poll();
        if (event.type == navigation::Event::Select ||
            event.type == navigation::Event::Back) {
            break;
        }
        if (autoCloseMs != 0 && millis() - startedMs >= autoCloseMs) {
            break;
        }
        delay(20);
    }
    navigation::waitRelease();
    return true;
}





bool assembleFrame(uint8_t* buffer, uint16_t total, const uint16_t* lens, size_t* outLen) {
    if (buffer == nullptr || lens == nullptr || outLen == nullptr || total == 0) {
        return false;
    }
    const size_t chunk = lens[0] > kFragmentHeader ? lens[0] - kFragmentHeader : 0;
    if (chunk == 0 || chunk > kSlotBytes - kFragmentHeader) {
        return false;
    }
    const size_t last = lens[total - 1] > kFragmentHeader ? lens[total - 1] - kFragmentHeader : 0;
    if (last == 0 || last > chunk) {
        return false;
    }
    const size_t frameLen = static_cast<size_t>(total - 1) * chunk + last;
    if (frameLen > static_cast<size_t>(total) * kSlotBytes || frameLen > kMaxFileBytes) {
        return false;
    }
    for (uint16_t i = 0; i < total; ++i) {
        if (lens[i] <= kFragmentHeader) {
            return false;  
        }
        const size_t body = lens[i] - kFragmentHeader;
        if (body > chunk || (i + 1 < total && body != chunk)) {
            return false;
        }
        
        std::memmove(buffer + static_cast<size_t>(i) * chunk,
                     buffer + static_cast<size_t>(i) * kSlotBytes + kFragmentHeader, body);
    }
    *outLen = frameLen;
    return true;
}

}  

void imageReset() {
    portENTER_CRITICAL(&g_xferLock);
    uint8_t* old = clearLocked();
    g_parkUsed = false;
    g_parkLen = 0;
    
    g_lost = kLostNone;
    portEXIT_CRITICAL(&g_xferLock);
    std::free(old);
}

bool imageAcceptWire(const uint8_t* data, size_t len) {
    if (data == nullptr || len < 1) {
        return false;
    }
    const uint8_t version = data[0];
    if (version != 1 && version != 2) {
        return false;
    }
    const size_t header = version == 1 ? 14 : 16;
    if (len < header + 8 + 1 || data[1] != 0x20 || data[2] > 7) {
        return false;
    }
    const uint8_t flags = data[11];
    if ((flags & 0x02) != 0) {
        return false;  
    }
    size_t offset = header + 8;
    if ((flags & 0x01) != 0) {
        
        if (len < offset + 8 || std::memcmp(data + offset, kBroadcastId, 8) != 0) {
            return false;
        }
        offset += 8;
    }
    const size_t payloadLen =
        version == 1 ? (static_cast<size_t>(data[12]) << 8) | data[13]
                     : be32(data + 12);
    if (payloadLen == 0 || payloadLen > kSlotBytes || payloadLen > len - offset) {
        return false;
    }

    if ((flags & 0x04) != 0) {
        
        
        
        const size_t prefix = version == 2 ? 4 : 2;
        if (payloadLen < prefix + 2) {
            return false;
        }
        const uint32_t plain =
            version == 2 ? be32(data + offset) : be16(data + offset);
        if (plain <= kFragmentHeader || plain > kSlotBytes) {
            return false;  
        }
        if (len > kParkMax) {
            return false;
        }
        portENTER_CRITICAL(&g_xferLock);
        if (g_parkUsed) {
            portEXIT_CRITICAL(&g_xferLock);
            return false;  
        }
        std::memcpy(g_park, data, len);
        g_parkLen = static_cast<uint16_t>(len);
        g_parkUsed = true;
        portEXIT_CRITICAL(&g_xferLock);
        return true;
    }

    if (payloadLen <= kFragmentHeader) {
        return false;
    }
    return storeFragment(data + offset, payloadLen, false);
}

bool imageDrainParked() {
    uint8_t frame[kParkMax];
    uint16_t len = 0;
    portENTER_CRITICAL(&g_xferLock);
    const bool used = g_parkUsed;
    if (used) {
        len = g_parkLen;
        std::memcpy(frame, g_park, len);
        g_parkUsed = false;
        g_parkLen = 0;
    }
    portEXIT_CRITICAL(&g_xferLock);
    if (!used) {
        return false;
    }
    Incoming incoming;
    if (!parseIncoming(frame, len, &incoming) || !incoming.isFragment) {
        ESP_LOGW(kTag, "parked frame rejected (len=%u)", static_cast<unsigned>(len));
        noteLost(kLostFrame);
        return true;
    }
    if (imageAcceptFragment(incoming)) {
        portENTER_CRITICAL(&g_xferLock);
        ++g_expanded;
        portEXIT_CRITICAL(&g_xferLock);
    }
    return true;
}

bool imageAcceptFragment(const Incoming& incoming) {
    if (incoming.fragmentLen == 0 ||
        incoming.fragmentLen > kSlotBytes - kFragmentHeader) {
        return false;
    }
    uint8_t payload[kSlotBytes];
    std::memcpy(payload, incoming.fragmentId, 8);
    payload[8] = static_cast<uint8_t>(incoming.fragmentIndex >> 8);
    payload[9] = static_cast<uint8_t>(incoming.fragmentIndex);
    payload[10] = static_cast<uint8_t>(incoming.fragmentTotal >> 8);
    payload[11] = static_cast<uint8_t>(incoming.fragmentTotal);
    payload[12] = incoming.fragmentType;
    std::memcpy(payload + kFragmentHeader, incoming.fragmentData, incoming.fragmentLen);
    return storeFragment(payload, kFragmentHeader + incoming.fragmentLen, true);
}

bool imageReady() {
    const uint32_t now = millis();
    portENTER_CRITICAL(&g_xferLock);
    uint8_t* stale = nullptr;
    uint16_t got = 0;
    uint16_t total = 0;
    if (g_active && !g_fileReady && now - g_lastMs > kFragmentTimeoutMs) {
        got = g_slotGot;
        total = g_slotTotal;
        stale = clearLocked();
        setLostLocked(kLostIncomplete);
    }
    const bool ready = g_fileReady;
    portEXIT_CRITICAL(&g_xferLock);
    if (stale != nullptr) {
        std::free(stale);
        ESP_LOGW(kTag, "transfer timeout: %u/%u frammenti", static_cast<unsigned>(got),
                 static_cast<unsigned>(total));
    }
    return ready;
}

bool imageActive() {
    portENTER_CRITICAL(&g_xferLock);
    const bool active = g_active || g_saving || g_parkUsed;
    portEXIT_CRITICAL(&g_xferLock);
    return active;
}

void imageProgress(uint16_t* got, uint16_t* total) {
    portENTER_CRITICAL(&g_xferLock);
    const uint16_t current = g_slotGot;
    const uint16_t expected = g_active ? g_slotTotal : 0;
    portEXIT_CRITICAL(&g_xferLock);
    if (got != nullptr) {
        *got = current;
    }
    if (total != nullptr) {
        *total = expected;
    }
}

uint8_t imageTakeLost() {
    portENTER_CRITICAL(&g_xferLock);
    const uint8_t lost = g_lost;
    g_lost = kLostNone;
    portEXIT_CRITICAL(&g_xferLock);
    return lost;
}

bool imageSave(char* pathOut, size_t cap) {
    if (pathOut != nullptr && cap > 0) {
        pathOut[0] = '\0';
    }
    
    
    uint8_t* frame = nullptr;
    uint16_t total = 0;
    uint8_t id[8] = {};
    uint16_t lens[kMaxSlots] = {};
    uint16_t expanded = 0;
    portENTER_CRITICAL(&g_xferLock);
    if (g_fileReady && g_slots != nullptr && !g_saving && g_slotTotal > 0) {
        frame = g_slots;
        total = g_slotTotal;
        expanded = g_expanded;
        std::memcpy(id, g_xferId, sizeof(id));
        std::memcpy(lens, g_slotLen, static_cast<size_t>(total) * sizeof(uint16_t));
        clearLocked();  
        std::memcpy(g_saveId, id, sizeof(g_saveId));
        g_saving = true;
    }
    portEXIT_CRITICAL(&g_xferLock);
    if (frame == nullptr) {
        return false;
    }

    const uint32_t startedMs = millis();
    logHeap("save start");
    
    
    const bool fbReleased = display::releaseFramebuffer();
    if (fbReleased) {
        logHeap("fb released");
    }

    Incoming file;
    uint8_t* tlv = nullptr;  
    bool mountedHere = false;
    bool saved = false;
    char path[64] = {};
    size_t frameLen = 0;

    if (!assembleFrame(frame, total, lens, &frameLen)) {
        ESP_LOGW(kTag, "assemblaggio fallito: %u frammenti", static_cast<unsigned>(total));
        noteLost(kLostFrame);
    } else {
        ESP_LOGI(kTag, "assembled: %u byte, %u frammenti (%u da deflate)",
                 static_cast<unsigned>(frameLen), static_cast<unsigned>(total),
                 static_cast<unsigned>(expanded));
        if (!parseIncoming(frame, frameLen, &file) || !file.isFile) {
            ESP_LOGW(kTag, "FILE immagine non valido (len=%u, free=%u largest=%u)",
                     static_cast<unsigned>(frameLen),
                     static_cast<unsigned>(esp_get_free_heap_size()),
                     static_cast<unsigned>(heap_caps_get_largest_free_block(MALLOC_CAP_8BIT)));
            noteLost(kLostFrame);
        } else if (file.fileLen < 4 || file.fileData[0] != 0xFF ||
                   file.fileData[1] != 0xD8 || file.fileData[file.fileLen - 2] != 0xFF ||
                   file.fileData[file.fileLen - 1] != 0xD9) {
            
            
            ESP_LOGW(kTag, "unsupported image: mime='%s' name='%s' bytes=%u", file.mime,
                     file.fileName, static_cast<unsigned>(file.fileLen));
            std::free(file.ownedPayload);
            noteLost(kLostFrame);
        } else {
            tlv = file.ownedPayload;
            char idHex[17] = {};
            for (size_t i = 0; i < 8; ++i) {
                std::snprintf(idHex + i * 2, 3, "%02x", static_cast<unsigned>(id[i]));
            }
            std::snprintf(path, sizeof(path), "%s/photo_%s.jpg", kPhotoDir, idHex);

            
            
            if (tlv != nullptr) {
                std::free(frame);
                frame = nullptr;
                logHeap("frame freed");
            }

            
            
            const bool wasMounted = orbit_store::sdMounted();
            if (!orbit_store::mountSd(1)) {
                ESP_LOGW(kTag, "SD non montata: foto non salvata");
            } else {
                mountedHere = !wasMounted;
                logHeap("sd mounted");
                const int mk = mkdir(kPhotoDir, 0777);
                if (mk != 0 && errno != EEXIST) {
                    ESP_LOGW(kTag, "mkdir %s errno=%d", kPhotoDir, errno);
                } else {
                    
                    
                    
                    unlink(kTempPath);
                    FILE* out = std::fopen(kTempPath, "wb");
                    if (out == nullptr) {
                        ESP_LOGW(kTag, "open %s failed (errno=%d)", kTempPath, errno);
                    } else {
                        const size_t wrote = std::fwrite(file.fileData, 1, file.fileLen, out);
                        
                        
                        const bool closed = std::fclose(out) == 0;
                        if (wrote != file.fileLen || !closed) {
                            ESP_LOGW(kTag, "scrittura %s fallita (%u/%u)", kTempPath,
                                     static_cast<unsigned>(wrote),
                                     static_cast<unsigned>(file.fileLen));
                            unlink(kTempPath);
                        } else {
                            std::remove(path);
                            if (std::rename(kTempPath, path) != 0) {
                                ESP_LOGW(kTag, "rename %s -> %s fallito", kTempPath, path);
                                unlink(kTempPath);
                            } else {
                                saved = true;
                                if (pathOut != nullptr && cap > 0) {
                                    std::snprintf(pathOut, cap, "%s", path);
                                }
                                ESP_LOGI(kTag, "saved %s (%u byte, frame %u, %s, %u ms)", path,
                                         static_cast<unsigned>(file.fileLen),
                                         static_cast<unsigned>(frameLen),
                                         tlv != nullptr ? "compressed" : "raw",
                                         static_cast<unsigned>(millis() - startedMs));
                            }
                        }
                    }
                }
            }
        }
    }

    
    
    
    std::free(tlv);
    std::free(frame);
    if (mountedHere) {
        orbit_store::unmountSd();
    }
    if (fbReleased && !display::restoreFramebuffer()) {
        ESP_LOGW(kTag, "framebuffer non ripristinato (disegno diretto)");
    }
    portENTER_CRITICAL(&g_xferLock);
    g_saving = false;
    std::memset(g_saveId, 0, sizeof(g_saveId));
    portEXIT_CRITICAL(&g_xferLock);
    logHeap(saved ? "save done ok" : "save done fail");
    return saved;
}

bool imageCleanupPart() {
    if (!orbit_store::sdMounted()) {
        return false;
    }
    return unlink(kTempPath) == 0;
}

bool showJpegFile(const char* path, uint32_t autoCloseMs) {
    if (path == nullptr) {
        return false;
    }
    
    const bool wasMounted = orbit_store::sdMounted();
    if (!wasMounted && !orbit_store::mountSd(1)) {
        ESP_LOGW(kTag, "SD non montata: %s", path);
        return false;
    }
    logHeap("view start");

    bool ok = false;
    bool fbReleased = false;
    FILE* file = std::fopen(path, "rb");
    if (file == nullptr) {
        ESP_LOGW(kTag, "open %s failed (errno=%d)", path, errno);
    } else {
        std::fseek(file, 0, SEEK_END);
        const long size = std::ftell(file);
        std::fseek(file, 0, SEEK_SET);
        if (size <= 4 || size > static_cast<long>(kMaxFileBytes)) {
            ESP_LOGW(kTag, "%s: dimensione non valida (%ld)", path, size);
            std::fclose(file);
        } else {
            
            
            
            JPEGDEC* jpeg = static_cast<JPEGDEC*>(std::malloc(sizeof(JPEGDEC)));
            if (jpeg == nullptr) {
                
                
                fbReleased = display::releaseFramebuffer();
                if (fbReleased) {
                    logHeap("view fb released");
                    jpeg = static_cast<JPEGDEC*>(std::malloc(sizeof(JPEGDEC)));
                }
            }
            if (jpeg == nullptr) {
                ESP_LOGW(kTag, "JPEGDEC non allocato (%u byte, largest=%u)",
                         static_cast<unsigned>(sizeof(JPEGDEC)),
                         static_cast<unsigned>(heap_caps_get_largest_free_block(MALLOC_CAP_8BIT)));
                std::fclose(file);
            } else {
                if (jpeg->open(file, static_cast<int>(size), closeFile, readFile, seekFile,
                               drawBlock) == 0) {
                    ESP_LOGW(kTag, "%s: JPEG non apribile", path);
                    jpeg->close();  
                } else {
                    ok = showStreamed(jpeg, autoCloseMs);  
                }
                std::free(jpeg);
            }
        }
    }

    
    
    if (fbReleased && !display::restoreFramebuffer()) {
        ESP_LOGW(kTag, "framebuffer non ripristinato (disegno diretto)");
    }
    if (!wasMounted) {
        orbit_store::unmountSd();
    }
    logHeap(ok ? "view done ok" : "view done fail");
    return ok;
}

}  

