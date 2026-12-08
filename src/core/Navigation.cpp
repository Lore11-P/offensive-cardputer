#include "Navigation.h"

#include <Arduino.h>

#include "M5Cardputer.h"
#include "NavCore.h"
#include "PowerTimer.h"

namespace navigation {
namespace {



KeyState s_last;

PendingKeys s_pending;

uint32_t s_heldAt = 0;
bool s_heldActive = false;
constexpr uint32_t kHeldActivityMs = 10000;

KeyState sampleKeyboard() {
    KeyState sample;
    auto& state = M5Cardputer.Keyboard.keysState();
    const int count = static_cast<int>(state.word.size());
    sample.count = count < kMaxKeys ? count : kMaxKeys;
    for (int i = 0; i < sample.count; ++i) {
        sample.word[i] = state.word[i];
    }
    sample.enter = state.enter;
    sample.back = state.del;
    for (char c : state.word) {
        if (c == '`') {
            sample.back = true;
            break;
        }
    }
    return sample;
}

}  

void begin() {
    M5Cardputer.update();
    s_last = sampleKeyboard();
    s_pending = PendingKeys{};
    s_heldActive = false;
}

void update() {
    M5Cardputer.update();
}

EventData poll() {
    M5Cardputer.update();

    
    
    
    if (M5Cardputer.Keyboard.isPressed() != 0) {
        const uint32_t now = millis();
        if (!s_heldActive || now - s_heldAt >= kHeldActivityMs) {
            s_heldActive = true;
            s_heldAt = now;
            powertimer::activity();
        }
    } else {
        s_heldActive = false;
    }

    
    
    powertimer::tick();

    const KeyState cur = sampleKeyboard();
    const EventData ev = stepKeys(s_last, cur, s_pending);

    
    if (ev.type != Event::None) {
        powertimer::activity();
    }

    s_last = cur;
    return ev;
}

bool pressed(char c) {
    return M5Cardputer.Keyboard.isKeyPressed(c);
}

bool enterPressed() {
    return M5Cardputer.Keyboard.keysState().enter;
}

bool backPressed() {
    return M5Cardputer.Keyboard.isKeyPressed('`') || M5Cardputer.Keyboard.keysState().del;
}

void waitRelease() {
    const uint32_t start = millis();
    for (;;) {
        M5Cardputer.update();
        if (M5Cardputer.Keyboard.isPressed() == 0) {
            break;
        }
        if (millis() - start > 3000) {
            break;  
        }
        delay(10);
    }
    
    s_last = sampleKeyboard();
    s_pending = PendingKeys{};
}

}  
