#pragma once

#include <cstddef>
#include <cstdint>

#include "orbit_bitchat/BitchatProtocol.h"

namespace orbit_bitchat {

// Public-channel image transfer: FRAGMENT (0x20) -> FILE (0x22) -> JPEG.
// State is owned here so both the chat UI and the serial diag can use it.
void imageReset();

// Fast path, called from the transport callback with the raw wire frame.
// An uncompressed fragment is indexed from its plain payload and stored in the
// transfer's slot array: one memcpy, no crypto, no queue. A compressed fragment
// carries its 13-byte fragment header *inside* the DEFLATE stream, so it cannot
// be indexed on the 4 KB NimBLE task: the whole frame is parked and the UI task
// inflates it in imageDrainParked(). Returns true when the frame was taken (the
// caller must not enqueue it); false means "handle it in the RX queue".
bool imageAcceptWire(const uint8_t* data, size_t len);

// Called from the UI task (and the serial diag) on every loop: expands a frame
// parked by imageAcceptWire() with parseIncoming() and stores its slice in the
// same transfer. Returns true when a parked frame was processed.
bool imageDrainParked();

// Queue path, called by the UI task for frames the fast path declined (signed
// fragments, or a full/racing slot array). Stores the already-expanded slice in
// the same slot array, so every path feeds one transfer.
bool imageAcceptFragment(const Incoming& incoming);

// True once every fragment of the current transfer arrived.
bool imageReady();
// True while a transfer is being received, written, or parked.
bool imageActive();
// Fragment progress (0/0 when idle).
void imageProgress(uint16_t* got, uint16_t* total);

// Why the last transfer was lost: 0 = nothing, 1 = incomplete (timeout or a
// dropped slice), 2 = could not allocate the slot array, 3 = busy (fragments
// arrived while a photo was being written), 4 = the assembled frame is not a
// valid JPEG FILE. Reading clears it.
uint8_t imageTakeLost();

// Expands the slots and writes /sd/photos/photo_<id>.jpg, uncompressed.
// Consumes the transfer: the buffer is detached at entry, so the write never
// runs against a transfer being received. Restores the framebuffer and unmounts
// the SD before returning, and removes every partial file.
bool imageSave(char* pathOut, size_t cap);

// Removes /sd/photos/.photo.part when the SD is mounted (it is never listed and
// only a reset during a write can leave it). Called from the SD menu.
bool imageCleanupPart();

// Streams a JPEG from the mounted SD and shows it full screen. The only
// allocation is JPEGDEC (17,884 B on this target), so it also works with an
// 8bpp framebuffer. autoCloseMs > 0 returns after that time (headless diag);
// 0 waits for Select/Back.
bool showJpegFile(const char* path, uint32_t autoCloseMs = 0);

}  // namespace orbit_bitchat
