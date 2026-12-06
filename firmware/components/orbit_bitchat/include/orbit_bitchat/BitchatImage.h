#pragma once

#include <cstddef>
#include <cstdint>

#include "orbit_bitchat/BitchatProtocol.h"

namespace orbit_bitchat {

// Decodes a baseline JPEG and shows it full-screen on the Cardputer.
// Blocks until Select/Back is pressed (or ~20 s), then returns.
// Returns false if the data is not a decodable JPEG.
bool showJpeg(const uint8_t* data, size_t len);

// Public-channel image transfer: FRAGMENT (0x20) -> FILE (0x22) -> JPEG.
// State is owned here so both the chat UI and the serial diag can use it.
void imageReset();
bool imageAcceptFragment(const Incoming& incoming);
// True once every fragment arrived and the timeout has not expired.
bool imageReady();
// Parses the reassembled packet, shows the image and resets the state.
// Returns false when the packet is not a supported image.
bool imageShow();

}  // namespace orbit_bitchat
