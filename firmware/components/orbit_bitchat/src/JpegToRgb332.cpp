#include "orbit_bitchat/JpegToRgb332.h"

#include <new>

#include "JPEGDEC.h"

namespace orbit_bitchat {
namespace {

struct Rgb332Target {
    uint8_t* out;
    int side;
    int srcW;
    int srcH;
    int dstW;
    int dstH;
    int offX;
    int offY;
};

uint8_t packRgb332(uint16_t px) {
    const uint8_t r3 = static_cast<uint8_t>((px >> 11) & 0x1F) >> 2;
    const uint8_t g3 = static_cast<uint8_t>((px >> 5) & 0x3F) >> 3;
    const uint8_t b2 = static_cast<uint8_t>(px & 0x1F) >> 3;
    return static_cast<uint8_t>((r3 << 5) | (g3 << 2) | b2);
}

int drawBlock(JPEGDRAW* draw) {
    if (draw == nullptr || draw->pPixels == nullptr || draw->pUser == nullptr ||
        draw->iWidth <= 0 || draw->iHeight <= 0) {
        return 0;
    }
    const Rgb332Target* target = static_cast<const Rgb332Target*>(draw->pUser);
    const int used =
        (draw->iWidthUsed > 0 && draw->iWidthUsed <= draw->iWidth) ? draw->iWidthUsed
                                                                    : draw->iWidth;
    const int x0 = draw->x;
    const int y0 = draw->y;
    const int x1 = x0 + used;
    const int y1 = y0 + draw->iHeight;
    for (int ty = 0; ty < target->dstH; ++ty) {
        const int sy = (ty * target->srcH) / target->dstH;
        if (sy < y0 || sy >= y1) {
            continue;
        }
        const uint16_t* row = draw->pPixels + static_cast<size_t>(sy - y0) * draw->iWidth;
        const int outY = target->offY + ty;
        for (int tx = 0; tx < target->dstW; ++tx) {
            const int sx = (tx * target->srcW) / target->dstW;
            if (sx < x0 || sx >= x1) {
                continue;
            }
            target->out[static_cast<size_t>(outY) * target->side + target->offX + tx] =
                packRgb332(row[sx - x0]);
        }
    }
    return 1;
}

}  

bool jpegToRgb332(const uint8_t* jpeg, size_t len, int outSide, uint8_t* out) {
    if (jpeg == nullptr || out == nullptr || len == 0 || len > 0x7FFFFFFF ||
        outSide < 8 || outSide > 128) {
        return false;
    }
    JPEGDEC* decoder = new (std::nothrow) JPEGDEC;
    if (decoder == nullptr) {
        return false;
    }
    bool ok = false;
    do {
        if (decoder->openRAM(const_cast<uint8_t*>(jpeg), static_cast<int>(len),
                             drawBlock) == 0) {
            break;
        }
        const int srcW = decoder->getWidth();
        const int srcH = decoder->getHeight();
        if (srcW <= 0 || srcH <= 0) {
            break;
        }
        int dstW = outSide;
        int dstH = outSide;
        if (srcW >= srcH) {
            dstH = (outSide * srcH) / srcW;
        } else {
            dstW = (outSide * srcW) / srcH;
        }
        if (dstW < 1) {
            dstW = 1;
        }
        if (dstH < 1) {
            dstH = 1;
        }
        Rgb332Target target = {out, outSide, srcW, srcH, dstW, dstH, (outSide - dstW) / 2,
                               (outSide - dstH) / 2};
        decoder->setUserPointer(&target);
        decoder->setPixelType(RGB565_LITTLE_ENDIAN);
        if (decoder->decode(0, 0, 0) != 1) {
            break;
        }
        uint32_t sumR = 0;
        uint32_t sumG = 0;
        uint32_t sumB = 0;
        const size_t count = static_cast<size_t>(dstW) * static_cast<size_t>(dstH);
        for (int ty = 0; ty < dstH; ++ty) {
            const size_t row = static_cast<size_t>(target.offY + ty) * outSide;
            for (int tx = 0; tx < dstW; ++tx) {
                const uint8_t v = out[row + target.offX + tx];
                sumR += (v >> 5) & 0x07;
                sumG += (v >> 2) & 0x07;
                sumB += v & 0x03;
            }
        }
        const uint8_t r3 = static_cast<uint8_t>((sumR * 7 + count * 8) / (count * 8) & 0x07);
        const uint8_t g3 = static_cast<uint8_t>((sumG * 7 + count * 8) / (count * 8) & 0x07);
        const uint8_t b2 = static_cast<uint8_t>((sumB * 3 + count * 4) / (count * 8) & 0x03);
        const uint8_t bg = static_cast<uint8_t>((r3 << 5) | (g3 << 2) | b2);
        for (int y = 0; y < outSide; ++y) {
            const bool insideY = y >= target.offY && y < target.offY + dstH;
            for (int x = 0; x < outSide; ++x) {
                const bool insideX = x >= target.offX && x < target.offX + dstW;
                if (!insideY || !insideX) {
                    out[static_cast<size_t>(y) * outSide + x] = bg;
                }
            }
        }
        ok = true;
    } while (false);
    decoder->close();
    delete decoder;
    return ok;
}

}  
