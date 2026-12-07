#include "orbit_bitchat/Bitchat.h"

#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>

#include "Display.h"
#include "MenuManager.h"
#include "Navigation.h"
#include "Ui.h"
#include "freertos/FreeRTOS.h"
#include "orbit_bitchat/BitchatImage.h"
#include "orbit_bitchat/BitchatProtocol.h"
#include "orbit_bitchat/BitchatTransport.h"
#include "orbit_compat.h"
#include "orbit_store/Store.h"

// Chat del canale pubblico #bluetooth. Il task NimBLE chiama onPacket():
// li' si parsifica soltanto, la cronologia e' un ring buffer protetto da
// portMUX e il disegno resta nel task UI.
namespace orbit_bitchat {
namespace {

constexpr size_t kHistoryMax = 8;
constexpr size_t kPeerMax = 8;
constexpr size_t kInputMax = 80;
constexpr uint32_t kAnnounceEveryMs = 5000;
constexpr size_t kLineChars = 38;
constexpr size_t kErrorMax = 48;
constexpr size_t kSenderMax = 16;

struct HistoryLine {
    char sender[kSenderMax] = {};
    char text[kMaxText + 1] = {};
    bool mine = false;
};

struct SeenPeer {
    uint8_t id[8] = {};
    char nickname[kSenderMax] = {};
    bool used = false;
};

HistoryLine g_history[kHistoryMax];
size_t g_historyStart = 0;
size_t g_historyCount = 0;
SeenPeer g_peers[kPeerMax];
size_t g_peerCount = 0;
size_t g_peerNext = 0;
portMUX_TYPE g_lock = portMUX_INITIALIZER_UNLOCKED;
volatile bool g_dirty = true;

Identity g_identity;
bool g_identityReady = false;
char g_lastError[kErrorMax] = {};
uint32_t g_nextAnnounceAt = 0;
// TX only: ANNOUNCE (161 B) and MESSAGE (174 B). File frames arrive as 469 B
// fragments and go straight to SD, so this buffer must not stay 96 KB.
uint8_t g_packet[512];

void copyFixed(char* out, size_t cap, const char* text) {
    if (out == nullptr || cap == 0) {
        return;
    }
    size_t written = 0;
    if (text != nullptr) {
        while (written + 1 < cap && text[written] != '\0') {
            out[written] = text[written];
            ++written;
        }
    }
    out[written] = '\0';
}

void setError(const char* text) {
    copyFixed(g_lastError, sizeof(g_lastError), text);
    g_dirty = true;
}

void pushHistoryLocked(const char* sender, const char* text, bool mine) {
    size_t slot;
    if (g_historyCount < kHistoryMax) {
        slot = (g_historyStart + g_historyCount) % kHistoryMax;
        ++g_historyCount;
    } else {
        slot = g_historyStart;
        g_historyStart = (g_historyStart + 1) % kHistoryMax;
    }
    HistoryLine& line = g_history[slot];
    copyFixed(line.sender, sizeof(line.sender), sender);
    copyFixed(line.text, sizeof(line.text), text);
    line.mine = mine;
    g_dirty = true;
}

void rememberPeerLocked(const Incoming& incoming) {
    if (incoming.nickname[0] == '\0') {
        return;
    }
    for (size_t i = 0; i < kPeerMax; ++i) {
        if (!g_peers[i].used ||
            std::memcmp(g_peers[i].id, incoming.senderId, 8) != 0) {
            continue;
        }
        copyFixed(g_peers[i].nickname, sizeof(g_peers[i].nickname),
                  incoming.nickname);
        g_dirty = true;
        return;
    }

    const size_t slot = g_peerCount < kPeerMax ? g_peerCount++ : g_peerNext;
    g_peerNext = (slot + 1) % kPeerMax;
    SeenPeer& peer = g_peers[slot];
    std::memcpy(peer.id, incoming.senderId, 8);
    copyFixed(peer.nickname, sizeof(peer.nickname), incoming.nickname);
    peer.used = true;
    g_dirty = true;
}

// Nome da mostrare per un MESSAGE: quello nel pacchetto, poi la cache degli
// ANNOUNCE, infine "peer" come da requisito per i mittenti sconosciuti.
void senderForLocked(const Incoming& incoming, char* out, size_t cap) {
    if (incoming.nickname[0] != '\0') {
        copyFixed(out, cap, incoming.nickname);
        return;
    }
    for (size_t i = 0; i < kPeerMax; ++i) {
        if (g_peers[i].used && g_peers[i].nickname[0] != '\0' &&
            std::memcmp(g_peers[i].id, incoming.senderId, 8) == 0) {
            copyFixed(out, cap, g_peers[i].nickname);
            return;
        }
    }
    copyFixed(out, cap, "peer");
}

// Callback del trasporto (task NimBLE): copia solo i byte e torna. Crypto e
// DEFLATE (stack pesante) girano nel task UI, non nello host NimBLE da 4 KB.
constexpr size_t kRxSlots = 8;
constexpr size_t kRxMax = 600;  // announce 161 / message 174 / app compressed <=512
struct RawPacket {
    uint16_t len;
    uint8_t data[kRxMax];
};
RawPacket g_rx[kRxSlots];
size_t g_rxHead = 0;
size_t g_rxTail = 0;
portMUX_TYPE g_rxLock = portMUX_INITIALIZER_UNLOCKED;

// Anti-replay: lo stesso frame può arrivare da due link o essere ritrasmesso.
// (sender, timestamp) identifica un messaggio: il timestamp è in millisecondi.
constexpr size_t kSeenMsgMax = 16;
struct SeenMessage {
    uint8_t sender[8];
    uint64_t timestamp;
};
SeenMessage g_seen[kSeenMsgMax];
size_t g_seenNext = 0;

bool seenMessage(const Incoming& incoming) {
    for (const SeenMessage& seen : g_seen) {
        if (seen.timestamp == incoming.timestamp &&
            std::memcmp(seen.sender, incoming.senderId, 8) == 0) {
            return true;
        }
    }
    g_seen[g_seenNext].timestamp = incoming.timestamp;
    std::memcpy(g_seen[g_seenNext].sender, incoming.senderId, 8);
    g_seenNext = (g_seenNext + 1) % kSeenMsgMax;
    return false;
}

void onPacket(const uint8_t* data, size_t len) {
    if (data == nullptr || len == 0) {
        return;
    }
    // Image slices are stored straight into the reassembly slot array here, on
    // the transport task: a 41-45 KB transfer then never depends on the 8-slot
    // queue below, so neither a full-screen redraw nor the editor can drop a
    // fragment. A compressed slice (its 13-byte header is inside the DEFLATE
    // stream, and puff needs ~3 KB of stack) is parked here and inflated by the
    // UI task in imageDrainParked(). Signed slices take the queue.
    if (imageAcceptWire(data, len)) {
        return;
    }
    if (len > kRxMax) {
        return;
    }
    portENTER_CRITICAL(&g_rxLock);
    const size_t slot = g_rxHead % kRxSlots;
    g_rx[slot].len = static_cast<uint16_t>(len);
    std::memcpy(g_rx[slot].data, data, len);
    if (g_rxHead - g_rxTail >= kRxSlots) {
        ++g_rxTail;  // full: scarta il più vecchio
    }
    ++g_rxHead;
    portEXIT_CRITICAL(&g_rxLock);
}

void drainIncoming() {
    // A compressed fragment parked by the transport callback is inflated first:
    // the RX ring below may already hold later slices of the same photo, and
    // the slot array wants them after their transfer exists.
    imageDrainParked();
    for (;;) {
        RawPacket packet;
        portENTER_CRITICAL(&g_rxLock);
        if (g_rxTail == g_rxHead) {
            portEXIT_CRITICAL(&g_rxLock);
            return;
        }
        packet = g_rx[g_rxTail % kRxSlots];
        ++g_rxTail;
        portEXIT_CRITICAL(&g_rxLock);

        Incoming incoming;
        if (!parseIncoming(packet.data, packet.len, &incoming)) {
            continue;
        }
        // Un nostro pacchetto ritrasmesso da un relay non deve creare un peer
        // fantasma né comparire come messaggio di un altro.
        if (g_identityReady &&
            std::memcmp(incoming.senderId, g_identity.peerId, 8) == 0) {
            continue;
        }
        if (incoming.isFragment) {
            imageAcceptFragment(incoming);
            continue;
        }
        if (incoming.isAnnounce) {
            portENTER_CRITICAL(&g_lock);
            rememberPeerLocked(incoming);
            portEXIT_CRITICAL(&g_lock);
            // Il primo ANNOUNCE verificato ci dà il clock: rispondiamo subito,
            // senza aspettare il prossimo tick di 5 s (l'app può chiudere prima).
            g_nextAnnounceAt = 0;
            g_dirty = true;
            continue;
        }
        if (!incoming.hasText || incoming.text[0] == '\0') {
            continue;
        }
        if (seenMessage(incoming)) {
            continue;
        }
        char sender[kSenderMax];
        portENTER_CRITICAL(&g_lock);
        senderForLocked(incoming, sender, sizeof(sender));
        pushHistoryLocked(sender, incoming.text, false);
        portEXIT_CRITICAL(&g_lock);
        g_dirty = true;
    }
}

void textFormat(int x, int y, uint16_t color, const char* fmt, ...) {
    char buffer[64];
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(buffer, sizeof(buffer), fmt, args);
    va_end(args);
    display::text(x, y, buffer, color, 0);
}

void drawChat() {
    g_dirty = false;

    // Snapshot sotto lock: il disegno non legge la cronologia condivisa.
    static HistoryLine lines[kHistoryMax];
    size_t count = 0;
    size_t seen = 0;
    char error[kErrorMax] = {};
    portENTER_CRITICAL(&g_lock);
    count = g_historyCount;
    for (size_t i = 0; i < count; ++i) {
        lines[i] = g_history[(g_historyStart + i) % kHistoryMax];
    }
    seen = g_peerCount;
    copyFixed(error, sizeof(error), g_lastError);
    portEXIT_CRITICAL(&g_lock);

    const int peers = transportPeerCount();
    const bool subscribed = transportHasSubscriber();

    display::clear();
    display::header("BitChat #bluetooth", "Bluetooth");
    textFormat(4, 24, display::kText, "Io: %s  peer:%d  visti:%u",
               g_identity.nickname, peers < 0 ? 0 : peers,
               static_cast<unsigned>(seen));
    if (error[0] != '\0') {
        textFormat(4, 34, display::kWarning, "Err: %.31s", error);
    } else {
        display::text(4, 34, "Err: nessuno", display::kTextDim, 0);
    }

    if (count == 0) {
        display::textCentered(68, "Canale vuoto", display::kTextDim, 0);
        display::textCentered(82, "ENTER per scrivere", display::kTextDim, 0);
    } else {
        int y = 44;
        for (size_t i = 0; i < count; ++i) {
            std::string line = std::string(lines[i].mine ? "Tu" : lines[i].sender) +
                               ": " + lines[i].text;
            if (line.size() > kLineChars) {
                line.resize(kLineChars - 1);
                line.push_back('~');
            }
            display::text(4, y, line,
                          lines[i].mine ? display::kAccent : display::kText, 0);
            y += 10;
        }
    }

    display::footer("ENTER=scrivi  ESC=esci", subscribed ? "SUB" : "OFF");
    display::push();
}

void drawEditor(const char* buffer, size_t len) {
    constexpr size_t kCols = 37;
    constexpr size_t kRows = 8;
    display::clear();
    display::header("BitChat #bluetooth", "Bluetooth");

    size_t first = 0;
    if (len > kCols * kRows) {
        first = ((len - kCols * kRows) / kCols) * kCols;
    }

    char line[kCols + 1];
    for (size_t row = 0; row < kRows; ++row) {
        const size_t start = first + row * kCols;
        if (start >= len) {
            break;
        }
        const size_t take = len - start < kCols ? len - start : kCols;
        std::memcpy(line, buffer + start, take);
        line[take] = '\0';
        display::text(4, 30 + static_cast<int>(row) * 11, line,
                      display::kText, 0);
    }

    const size_t cursor = len - first;
    display::text(4 + static_cast<int>(cursor % kCols) * 6,
                  30 + static_cast<int>(cursor / kCols) * 11, "_",
                  display::kAccent, 0);
    display::footer("ENTER=invia  `=annulla");
    display::push();
}

// Called from every UI loop (chat and editor): imageSave() consumes a
// completed transfer and reports a failed or incomplete one on the chat.
// Returns true when it changed what is on screen (the save gives the
// framebuffer back, so a caller that draws one shot must redraw).
bool serviceImage() {
    if (imageReady()) {
        char path[64] = {};
        if (imageSave(path, sizeof(path))) {
            portENTER_CRITICAL(&g_lock);
            g_lastError[0] = '\0';
            pushHistoryLocked("BitChat", "Foto salvata in /sd/photos", false);
            portEXIT_CRITICAL(&g_lock);
        } else {
            // imageSave() consumes the transfer; the reason it recorded is the
            // one to show (it may be "not a JPEG" or "SD absent").
            const uint8_t why = imageTakeLost();
            setError(why == 2   ? "foto non salvata: memoria"
                     : why == 4 ? "foto non valida"
                                : "foto non salvata (SD?)");
        }
        g_dirty = true;
        return true;
    }
    const uint8_t lost = imageTakeLost();
    switch (lost) {
        case 1:
            setError("foto incompleta: ritrasmetti");
            return true;
        case 2:
            setError("foto non ricevuta: memoria");
            return true;
        case 3:
            setError("foto occupata: ritrasmetti");
            return true;
        case 4:
            setError("foto non valida");
            return true;
        default:
            return false;
    }
}

// Input locale: ENTER conferma, backtick (ESC) annulla, backspace cancella.
bool editText(char* out, size_t cap) {
    char buffer[kInputMax + 1] = {};
    size_t len = 0;
    bool redraw = true;

    navigation::waitRelease();
    for (;;) {
        navigation::update();
        const navigation::EventData event = navigation::poll();
        // The photo is stored by the transport callback; the editor still has
        // to drain messages and consume a completed transfer, otherwise a
        // photo that arrives while typing is stored late or lost.
        drainIncoming();
        if (serviceImage()) {
            redraw = true;
        }
        if (event.type == navigation::Event::Select) {
            copyFixed(out, cap, buffer);
            return true;
        }
        if (event.type == navigation::Event::Back) {
            if (navigation::backspacePressed() && len > 0) {
                buffer[--len] = '\0';
                redraw = true;
            } else if (!navigation::backspacePressed()) {
                return false;  // backtick/ESC
            }
        } else if (event.type == navigation::Event::Text && len < kInputMax) {
            if (event.ch >= 0x20 && event.ch < 0x7F) {
                buffer[len++] = event.ch;
                buffer[len] = '\0';
                redraw = true;
            }
        } else if (len < kInputMax) {
            // Le frecce sono caratteri fisici sulla Cardputer.
            char c = 0;
            if (event.type == navigation::Event::Up) {
                c = ';';
            } else if (event.type == navigation::Event::Down) {
                c = '.';
            } else if (event.type == navigation::Event::Left) {
                c = ',';
            } else if (event.type == navigation::Event::Right) {
                c = '/';
            }
            if (c != 0) {
                buffer[len++] = c;
                buffer[len] = '\0';
                redraw = true;
            }
        }
        if (redraw) {
            drawEditor(buffer, len);
            redraw = false;
        }
        delay(imageActive() ? 5 : 25);
    }
}

bool sendText(const char* text) {
    if (!g_identityReady) {
        setError("identita' non pronta");
        return false;
    }
    if (!clockSynced()) {
        setError("attendo clock dal peer");
        return false;
    }
    size_t len = 0;
    if (!buildMessage(g_identity, text, g_packet, sizeof(g_packet), &len)) {
        setError("MESSAGE: build fallita");
        return false;
    }
    if (transportSend(g_packet, len) <= 0) {
        setError("nessun peer sottoscritto");
        return false;
    }
    portENTER_CRITICAL(&g_lock);
    pushHistoryLocked(g_identity.nickname, text, true);
    portEXIT_CRITICAL(&g_lock);
    return true;
}

void maybeAnnounce(uint32_t now) {
    if (static_cast<int32_t>(now - g_nextAnnounceAt) < 0) {
        return;
    }
    g_nextAnnounceAt = now + kAnnounceEveryMs;
    if (!transportHasSubscriber()) {
        return;
    }
    if (!clockSynced()) {
        setError("attendo clock dal peer");
        return;
    }
    size_t len = 0;
    if (!buildAnnounce(g_identity, g_packet, sizeof(g_packet), &len)) {
        setError("ANNOUNCE: build fallita");
        return;
    }
    if (transportSend(g_packet, len) <= 0) {
        setError("ANNOUNCE non inviato");
    }
}

void runChat() {
    g_historyStart = 0;
    g_historyCount = 0;
    g_peerCount = 0;
    g_peerNext = 0;
    g_lastError[0] = '\0';
    g_dirty = true;
    std::memset(g_peers, 0, sizeof(g_peers));
    std::memset(g_seen, 0, sizeof(g_seen));
    g_seenNext = 0;
    imageReset();
    // The chat does not need the SD: release the FATFS mount (~16-37 KB) so
    // the slot array always has one contiguous block, even after a visit to
    // Strumenti -> Scheda SD. Safe here: every other screen has closed its
    // files before returning.
    orbit_store::unmountSd();
    // After a game the heap can be too fragmented for a 64,800 B sprite and
    // Display.cpp falls back to 8bpp. Try the 16bpp upgrade once now that the
    // SD is gone; it is a no-op when the sprite is already 16bpp.
    display::restoreFramebuffer();
    // Frame rimasti dalla sessione precedente non devono entrare in questa.
    portENTER_CRITICAL(&g_rxLock);
    g_rxHead = 0;
    g_rxTail = 0;
    portEXIT_CRITICAL(&g_rxLock);

    if (!identityEnsure(&g_identity)) {
        ui::message("BitChat",
                    {"!Identita' non disponibile.", "Controlla la NVS e riprova."},
                    "BitChat");
        return;
    }
    g_identityReady = true;
    transportSetPeerId(g_identity.peerId);

    if (!transportStart(onPacket)) {
        g_identityReady = false;
        ui::message("BitChat",
                    {"!Trasporto BLE non avviato.", "Riprova tra qualche secondo."},
                    "BitChat");
        transportStop();
        return;
    }

    g_nextAnnounceAt = 0;
    navigation::waitRelease();
    bool running = true;
    uint32_t lastDraw = 0;
    while (running) {
        navigation::update();
        const navigation::EventData event = navigation::poll();
        const uint32_t now = millis();
        drainIncoming();
        serviceImage();
        maybeAnnounce(now);

        if (event.type == navigation::Event::Select) {
            navigation::waitRelease();
            char text[kInputMax + 1] = {};
            if (editText(text, sizeof(text)) && text[0] != '\0') {
                sendText(text);
            }
            navigation::waitRelease();
            g_dirty = true;
        } else if (event.type == navigation::Event::Back) {
            running = false;
        }

        if (g_dirty || now - lastDraw >= 1000) {
            drawChat();
            lastDraw = now;
        }
        // While a transfer runs, poll the radio every 2 ms: a full-screen
        // redraw is enough to lose a burst if the queue is the only place a
        // slice can land (signed slices still use it).
        delay(imageActive() ? 2 : 25);
    }

    g_identityReady = false;
    imageReset();
    transportStop();
    navigation::waitRelease();
}

}  // namespace

void runMenu() {
    MenuManager menu("BitChat", "Bluetooth");
    menu.addItem("Canale #bluetooth", "chat", runChat);
    menu.addItem("Info", "info", [] {
        ui::message("BitChat",
                    {">App ufficiale BitChat iOS/Android.",
                     "Solo canale pubblico #bluetooth:",
                     "annunci e messaggi broadcast.",
                     "Nessun messaggio privato Noise.",
                     "Tieni l'app nelle vicinanze."},
                    "BitChat");
    });
    menu.setHint("ENTER=apri  `=indietro");
    menu.run(true);
}

}  // namespace orbit_bitchat
