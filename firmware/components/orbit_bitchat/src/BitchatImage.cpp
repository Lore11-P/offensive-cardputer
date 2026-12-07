#include "orbit_bitchat/BitchatImage.h"

#include <cstdlib>
#include <cstring>

#include <fcntl.h>
#include <unistd.h>

#include <esp_heap_caps.h>
#include <esp_log.h>

#include "Display.h"
#include "Navigation.h"
#include "orbit_compat.h"
#include "orbit_store/Store.h"
#include "JPEGDEC.h"
extern "C" {
#include "puff.h"
}

namespace orbit_bitchat {
namespace {

constexpr char kTag[] = "orbit_bitchat-img";
constexpr uint32_t kFragmentTimeoutMs = 15000;

struct View {
    int x0;
    int y0;
};
View g_view;

uint8_t* g_fragBuf = nullptr;
size_t g_fragCap = 0;
size_t g_fragLen = 0;
uint16_t g_fragChunk = 0;
uint16_t g_fragTotal = 0;
uint16_t g_fragGot = 0;
uint8_t g_fragId[8] = {};
uint8_t g_fragSeen[kMaxFragments / 8] = {};
uint32_t g_fragLastMs = 0;
bool g_fragActive = false;
bool g_fileReady = false;
bool g_fbReleased = false;

// JPEGDEC calls this for each MCU block with a pitch of draw->iWidth pixels.
// Rows outside the screen are clipped (portrait images are centre-cropped).
int drawBlock(JPEGDRAW* draw) {
    if (draw == nullptr || draw->pPixels == nullptr) {
        return 0;
    }
    const int used = draw->iWidthUsed > 0 ? draw->iWidthUsed : draw->iWidth;
    for (int row = 0; row < draw->iHeight; ++row) {
        const int y = g_view.y0 + draw->y + row;
        if (y < 0 || y >= display::height()) {
            continue;
        }
        display::g().pushImage(g_view.x0 + draw->x, y, used, 1,
                               draw->pPixels + row * draw->iWidth);
    }
    return 1;
}

}  // namespace

void imageReset() {
    std::free(g_fragBuf);
    g_fragBuf = nullptr;
    g_fragCap = 0;
    g_fragLen = 0;
    g_fragChunk = 0;
    g_fragTotal = 0;
    g_fragGot = 0;
    g_fragActive = false;
    g_fileReady = false;
    std::memset(g_fragSeen, 0, sizeof(g_fragSeen));
    std::memset(g_fragId, 0, sizeof(g_fragId));
    if (g_fbReleased) {
        display::restoreFramebuffer();
        g_fbReleased = false;
    }
}

bool imageAcceptFragment(const Incoming& incoming) {
    const uint32_t now = millis();
    if (g_fragActive && now - g_fragLastMs > kFragmentTimeoutMs) {
        ESP_LOGW(kTag, "transfer timeout");
        imageReset();
    }
    g_fragLastMs = now;

    if (!g_fragActive) {
        if (incoming.fragmentIndex != 0 || incoming.fragmentLen == 0) {
            return false;  // the first slice fixes the chunk size
        }
        if (incoming.fragmentTotal == 0 || incoming.fragmentTotal > kMaxFragments) {
            return false;
        }
        const size_t cap = static_cast<size_t>(incoming.fragmentTotal) * incoming.fragmentLen;
        if (cap == 0 || cap > kMaxFileBytes) {
            ESP_LOGW(kTag, "image too large: %u byte", static_cast<unsigned>(cap));
            return false;
        }
        // The BT stack leaves only ~12 KB free after transport start. The 63 KB
        // sprite is the only large block: release it (direct drawing) to make
        // room for the reassembly buffer, then restore it in imageReset().
        if (cap > heap_caps_get_largest_free_block(MALLOC_CAP_8BIT) && !g_fbReleased) {
            g_fbReleased = display::releaseFramebuffer();
            ESP_LOGI(kTag, "framebuffer released=%d", g_fbReleased ? 1 : 0);
        }
        g_fragBuf = static_cast<uint8_t*>(std::malloc(cap));
        if (g_fragBuf == nullptr) {
            ESP_LOGE(kTag, "no memory for %u byte (free=%u largest=%u)",
                     static_cast<unsigned>(cap), static_cast<unsigned>(esp_get_free_heap_size()),
                     static_cast<unsigned>(heap_caps_get_largest_free_block(MALLOC_CAP_8BIT)));
            if (g_fbReleased) {
                display::restoreFramebuffer();
                g_fbReleased = false;
            }
            return false;
        }
        g_fragCap = cap;
        g_fragChunk = incoming.fragmentLen;
        g_fragTotal = incoming.fragmentTotal;
        g_fragGot = 0;
        g_fragLen = 0;
        g_fragActive = true;
        std::memcpy(g_fragId, incoming.fragmentId, 8);
        std::memset(g_fragSeen, 0, sizeof(g_fragSeen));
        ESP_LOGI(kTag, "start: %u frammenti x %u byte (cap %u)", g_fragTotal, g_fragChunk,
                 static_cast<unsigned>(g_fragCap));
    } else if (std::memcmp(g_fragId, incoming.fragmentId, 8) != 0) {
        imageReset();
        return false;  // a different transfer: wait for its first slice
    }

    if (incoming.fragmentIndex >= g_fragTotal || incoming.fragmentLen > g_fragChunk) {
        return false;
    }
    if (incoming.fragmentIndex != g_fragTotal - 1 && incoming.fragmentLen != g_fragChunk) {
        return false;
    }
    const size_t offset = static_cast<size_t>(incoming.fragmentIndex) * g_fragChunk;
    if (offset + incoming.fragmentLen > g_fragCap) {
        return false;
    }
    const uint8_t mask = static_cast<uint8_t>(1u << (incoming.fragmentIndex & 7));
    if ((g_fragSeen[incoming.fragmentIndex >> 3] & mask) == 0) {
        g_fragSeen[incoming.fragmentIndex >> 3] |= mask;
        ++g_fragGot;
    }
    std::memcpy(g_fragBuf + offset, incoming.fragmentData, incoming.fragmentLen);
    if (offset + incoming.fragmentLen > g_fragLen) {
        g_fragLen = offset + incoming.fragmentLen;
    }
    if (g_fragGot == g_fragTotal) {
        g_fileReady = true;
        ESP_LOGI(kTag, "complete: %u byte", static_cast<unsigned>(g_fragLen));
    }
    return true;
}

bool imageReady() {
    if (g_fragActive && millis() - g_fragLastMs > kFragmentTimeoutMs) {
        ESP_LOGW(kTag, "transfer timeout");
        imageReset();
    }
    return g_fileReady;
}

static int fileRead(void* ctx, unsigned char* buf, int len) {
    const int fd = *static_cast<int*>(ctx);
    const ssize_t n = read(fd, buf, static_cast<size_t>(len));
    return static_cast<int>(n);
}

bool showCompressedFile(const FileFrame& frame) {
    const char* path = "/sd/orbit_img.bin";
    bool mounted = orbit_store::mountSd();
    if (!mounted) {
        path = "/littlefs/orbit_img.bin";
        mounted = orbit_store::mountLittleFs();
    }
    if (!mounted) {
        ESP_LOGW(kTag, "nessun filesystem per lo streaming");
        return false;
    }
    int fd = open(path, O_RDWR | O_CREAT | O_TRUNC, 0666);
    if (fd < 0) {
        ESP_LOGW(kTag, "open %s failed", path);
        return false;
    }
    size_t written = 0;
    while (written < frame.payloadLen) {
        const ssize_t n = write(fd, frame.payload + written, frame.payloadLen - written);
        if (n <= 0) {
            ESP_LOGW(kTag, "write immagine fallita");
            close(fd);
            unlink(path);
            return false;
        }
        written += static_cast<size_t>(n);
    }
    close(fd);

    // The compressed frame is on flash; release its RAM before allocating the
    // decompressed TLV (37-45 KB).
    std::free(g_fragBuf);
    g_fragBuf = nullptr;
    g_fragCap = 0;

    uint8_t* tlv = static_cast<uint8_t*>(std::malloc(frame.originalSize + 1));
    if (tlv == nullptr) {
        ESP_LOGE(kTag, "no TLV memory: %u (free=%u largest=%u)",
                 static_cast<unsigned>(frame.originalSize),
                 static_cast<unsigned>(esp_get_free_heap_size()),
                 static_cast<unsigned>(heap_caps_get_largest_free_block(MALLOC_CAP_8BIT)));
        unlink(path);
        return false;
    }

    fd = open(path, O_RDONLY);
    if (fd < 0) {
        std::free(tlv);
        unlink(path);
        return false;
    }
    uint8_t hdr[2] = {};
    const off_t skip = static_cast<off_t>(frame.prefixBytes);
    lseek(fd, skip, SEEK_SET);
    const ssize_t hdrLen = read(fd, hdr, sizeof(hdr));
    const bool zlib = hdrLen == 2 && (hdr[0] & 0x0F) == 8 &&
                      (((static_cast<unsigned>(hdr[0]) << 8) | hdr[1]) % 31) == 0;
    lseek(fd, static_cast<off_t>(skip + (zlib ? 2 : 0)), SEEK_SET);

    unsigned long outLen = frame.originalSize;
    const int rc = puff_stream(tlv, &outLen, fileRead, &fd);
    close(fd);
    unlink(path);
    if (rc != 0 || outLen != frame.originalSize) {
        ESP_LOGW(kTag, "inflate rc=%d zlib=%d out=%lu/%lu", rc, zlib ? 1 : 0, outLen,
                 static_cast<unsigned long>(frame.originalSize));
        std::free(tlv);
        return false;
    }

    Incoming file;
    if (!parseFileTlv(tlv, outLen, &file) || !file.isFile || file.fileLen < 4 ||
        file.fileData[0] != 0xFF || file.fileData[1] != 0xD8) {
        ESP_LOGW(kTag, "TLV immagine non valido");
        std::free(tlv);
        return false;
    }
    ESP_LOGI(kTag, "stream file: mime='%s' name='%s' bytes=%u", file.mime, file.fileName,
             static_cast<unsigned>(file.fileLen));
    const bool ok = showJpeg(file.fileData, file.fileLen);
    if (ok) {
        ESP_LOGI(kTag, "shown");
    } else {
        ESP_LOGW(kTag, "jpeg decode failed");
    }
    std::free(tlv);
    return ok;
}

bool imageShow() {
    Incoming file;
    if (g_fragBuf != nullptr && g_fragLen != 0 &&
        parseIncoming(g_fragBuf, g_fragLen, &file) && file.isFile) {
        if (file.fileLen < 4 || file.fileData[0] != 0xFF || file.fileData[1] != 0xD8) {
            ESP_LOGW(kTag, "unsupported image: mime='%s' name='%s' bytes=%u", file.mime,
                     file.fileName, static_cast<unsigned>(file.fileLen));
            std::free(file.ownedPayload);
            imageReset();
            return false;
        }
        ESP_LOGI(kTag, "file: mime='%s' name='%s' bytes=%u", file.mime, file.fileName,
                 static_cast<unsigned>(file.fileLen));
        const bool ok = showJpeg(file.fileData, file.fileLen);
        if (!ok) {
            ESP_LOGW(kTag, "jpeg decode failed");
        } else {
            ESP_LOGI(kTag, "shown");
        }
        std::free(file.ownedPayload);
        imageReset();
        return ok;
    }

    // The in-RAM path needs compressed + decompressed buffers at once. For
    // 37-45 KB phone photos that does not fit: verify the frame, park the
    // compressed payload on LittleFS, free the frame, then inflate with input
    // pulled from the file into a single TLV buffer.
    if (g_fragBuf != nullptr && g_fragLen != 0) {
        FileFrame frame;
        if (verifyFileFrame(g_fragBuf, g_fragLen, &frame) && frame.compressed) {
            const bool ok = showCompressedFile(frame);
            imageReset();
            return ok;
        }
        ESP_LOGW(kTag, "invalid packet v=%u type=%02x flags=%02x plen=%u len=%u",
                 g_fragBuf[0], g_fragBuf[1], g_fragBuf[11],
                 static_cast<unsigned>((g_fragBuf[12] << 8) | g_fragBuf[13]),
                 static_cast<unsigned>(g_fragLen));
    }
    imageReset();
    return false;
}

bool showJpeg(const uint8_t* data, size_t len) {
    if (data == nullptr || len < 4 || data[0] != 0xFF || data[1] != 0xD8) {
        return false;
    }
    JPEGDEC* jpeg = static_cast<JPEGDEC*>(std::malloc(sizeof(JPEGDEC)));
    if (jpeg == nullptr) {
        return false;
    }
    bool ok = false;
    if (jpeg->openRAM(const_cast<uint8_t*>(data), static_cast<int>(len), drawBlock)) {
        const int srcW = jpeg->getWidth();
        const int srcH = jpeg->getHeight();
        int scale = 0;
        while (scale < 3 && (srcW >> scale) > display::width()) {
            ++scale;
        }
        const int outW = srcW >> scale;
        const int outH = srcH >> scale;
        if (outW <= 0 || outH <= 0 || outW > display::width()) {
            jpeg->close();
            std::free(jpeg);
            return false;
        }
        g_view.x0 = (display::width() - outW) / 2;
        g_view.y0 = (display::height() - outH) / 2;
        jpeg->setPixelType(RGB565_LITTLE_ENDIAN);
        display::clear(display::kBlack);
        ok = jpeg->decode(0, 0, scale) == 1;
        jpeg->close();
    }
    std::free(jpeg);
    if (!ok) {
        return false;
    }

    display::push();
    display::footer("OK: torna", "");
    display::push();
    for (int i = 0; i < 700; ++i) {  // ~21 s, poi torna da sola
        navigation::update();
        const navigation::EventData event = navigation::poll();
        if (event.type == navigation::Event::Select ||
            event.type == navigation::Event::Back) {
            break;
        }
        delay(30);
    }
    navigation::waitRelease();
    return true;
}

}  // namespace orbit_bitchat

