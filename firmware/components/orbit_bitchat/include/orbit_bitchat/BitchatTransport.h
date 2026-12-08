#pragma once

#include <cstddef>
#include <cstdint>




namespace orbit_bitchat {

using PacketCallback = void (*)(const uint8_t* data, size_t len);





void transportSetPeerId(const uint8_t peerId[8]);
bool transportStart(PacketCallback callback);
void transportStop();
bool transportRunning();



int transportSend(const uint8_t* data, size_t len);


int transportPeerCount();
bool transportHasSubscriber();

}  
