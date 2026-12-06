#pragma once

#include <cstddef>
#include <cstdint>

// NimBLE transport for the BitChat GATT mesh: advertise as a peer, scan and
// connect as central, serve the official service/characteristic, notify and
// write raw BitChat packets. No protocol logic lives here.
namespace orbit_bitchat {

using PacketCallback = void (*)(const uint8_t* data, size_t len);

// Starts NimBLE (idempotent per session). Returns false if the stack or GATT
// service cannot start. The callback is invoked from the NimBLE host task.
// Optional: official apps read the 8-byte peer ID from the scan-response
// service data. Call before transportStart (or while running to refresh adv).
void transportSetPeerId(const uint8_t peerId[8]);
bool transportStart(PacketCallback callback);
void transportStop();
bool transportRunning();

// Sends one raw packet to every connected/subscribed peer. Returns the number
// of peers that accepted the write/notification.
int transportSend(const uint8_t* data, size_t len);

// Number of connected peers and whether at least one is subscribed.
int transportPeerCount();
bool transportHasSubscriber();

}  // namespace orbit_bitchat
