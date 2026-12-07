// NimBLE transport for the official BitChat GATT mesh.
//
// One GATT service/characteristic (official UUIDs), advertising + scan,
// peripheral role (we serve) and central role (we connect, subscribe and
// notify) running together, up to kMaxPeers links. Packet parsing and crypto
// live in BitchatProtocol; this file only moves raw bytes.
//
// Start/stop/send are expected to be called from the UI task only. Peer state
// is touched by the NimBLE host task, so every access is under g_lock and no
// NimBLE call is made while holding it.

#include "orbit_bitchat/BitchatTransport.h"

#include <cstdint>
#include <cstring>

#include "esp_err.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "freertos/timers.h"
#include "host/ble_hs.h"
#include "host/ble_hs_id.h"
#include "host/util/util.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "os/os_mbuf.h"
#include "services/gap/ble_svc_gap.h"
#include "services/gatt/ble_svc_gatt.h"

namespace orbit_bitchat {
namespace {

constexpr char kTag[] = "bitchat-ble";
constexpr char kDeviceName[] = "ORBIT";
constexpr char kServiceUuidStr[] = "F47B5E2D-4A9E-4C5A-9B3F-8E1D2C3A4B5C";
constexpr char kCharUuidStr[] = "A1B2C3D4-E5F6-4A5B-8C9D-0E1F2A3B4C5D";

constexpr size_t kMaxPeers = 3;
constexpr size_t kMaxSend = 512;       // padded BitChat packets are 256 or 512
constexpr size_t kMaxRx = 2048;        // one ATT PDU is <= MTU-3; headroom
constexpr uint16_t kPreferredMtu = 517;
constexpr uint32_t kConnectTimeoutMs = 10000;
constexpr uint32_t kSamePeerRetryMs = 10000;
constexpr uint16_t kAdvItvlMin = 0x30;  // 30 ms
constexpr uint16_t kAdvItvlMax = 0x60;  // 60 ms
constexpr uint16_t kScanItvl = 0x60;    // 60 ms
constexpr uint16_t kScanWindow = 0x30;  // 30 ms, 50% duty
constexpr uint32_t kRestartDelayMs = 30;
// Diagnosi: con scan attivo il central non completa il link (timeout ~500 ms).
// Il ruolo central è opzionale: il telefono si connette comunque a noi.
constexpr bool kEnableCentralRole = false;

struct Peer {
    uint16_t conn = BLE_HS_CONN_HANDLE_NONE;
    uint16_t chr = 0;       // remote characteristic value handle (central)
    uint16_t svcStart = 0;  // remote service range, discovery scratch
    uint16_t svcEnd = 0;
    uint8_t addr[6] = {};
    bool central = false;   // true: we connected to the peer as GATT client
    bool ready = false;     // discovery/CCCD done, usable for TX
    bool subscribed = false;
};

Peer g_peers[kMaxPeers];
portMUX_TYPE g_lock = portMUX_INITIALIZER_UNLOCKED;

PacketCallback g_callback = nullptr;
volatile bool g_running = false;
volatile bool g_synced = false;
bool g_hostInited = false;

uint8_t g_ownAddrType = BLE_OWN_ADDR_PUBLIC;
uint8_t g_selfAddr[6] = {};
bool g_selfAddrValid = false;
uint8_t g_scanPeerId[8] = {};
bool g_scanPeerIdValid = false;

ble_uuid_any_t g_svcUuid;
ble_uuid_any_t g_chrUuid;
ble_gatt_chr_def g_chrDefs[2];
ble_gatt_svc_def g_svcDefs[2];
uint16_t g_chrValHandle = 0;

// Central connect serialization: NimBLE cannot scan and initiate at once.
volatile bool g_connecting = false;
uint8_t g_attemptAddr[6] = {};
bool g_attemptValid = false;
uint8_t g_lastAttemptAddr[6] = {};
bool g_lastAttemptValid = false;
uint32_t g_lastAttemptMs = 0;

// Advertising/scan restart must run outside the host task (NimBLE requires it
// for advertising). The timer task performs the actual calls. Timer and mutex
// are created once and kept for the process lifetime: deleting them while a
// callback is in flight would race with transportStop().
TimerHandle_t g_restartTimer = nullptr;
SemaphoreHandle_t g_restartLock = nullptr;
volatile bool g_needAdv = false;
volatile bool g_needScan = false;

uint8_t g_rxBuf[kMaxRx];

int gapEvent(struct ble_gap_event* event, void* arg);
bool startAdvertising(void);
void startScan(void);
void startDiscovery(uint16_t conn_handle);

void clearPeer(Peer* peer) {
    *peer = Peer{};
}

Peer* findPeerLocked(uint16_t conn) {
    for (Peer& peer : g_peers) {
        if (peer.conn == conn) {
            return &peer;
        }
    }
    return nullptr;
}

size_t peerCountLocked(void) {
    size_t count = 0;
    for (const Peer& peer : g_peers) {
        if (peer.conn != BLE_HS_CONN_HANDLE_NONE) {
            ++count;
        }
    }
    return count;
}

bool addressConnectedLocked(const uint8_t addr[6]) {
    for (const Peer& peer : g_peers) {
        if (peer.conn != BLE_HS_CONN_HANDLE_NONE &&
            std::memcmp(peer.addr, addr, 6) == 0) {
            return true;
        }
    }
    return false;
}

bool addPeer(uint16_t conn, bool central, const uint8_t addr[6]) {
    portENTER_CRITICAL(&g_lock);
    Peer* slot = nullptr;
    for (Peer& peer : g_peers) {
        if (peer.conn == BLE_HS_CONN_HANDLE_NONE) {
            slot = &peer;
            break;
        }
    }
    if (slot == nullptr) {
        portEXIT_CRITICAL(&g_lock);
        return false;
    }
    clearPeer(slot);
    slot->conn = conn;
    slot->central = central;
    slot->ready = !central;  // peripheral is immediately writable
    std::memcpy(slot->addr, addr, sizeof(slot->addr));
    portEXIT_CRITICAL(&g_lock);
    return true;
}

void removePeer(uint16_t conn) {
    portENTER_CRITICAL(&g_lock);
    Peer* peer = findPeerLocked(conn);
    if (peer != nullptr) {
        clearPeer(peer);
    }
    portEXIT_CRITICAL(&g_lock);
}

void setPeerSubscribed(uint16_t conn, bool subscribed) {
    portENTER_CRITICAL(&g_lock);
    Peer* peer = findPeerLocked(conn);
    if (peer != nullptr) {
        peer->subscribed = subscribed;
    }
    portEXIT_CRITICAL(&g_lock);
}

void setPeerService(uint16_t conn, uint16_t start, uint16_t end) {
    portENTER_CRITICAL(&g_lock);
    Peer* peer = findPeerLocked(conn);
    if (peer != nullptr) {
        peer->svcStart = start;
        peer->svcEnd = end;
    }
    portEXIT_CRITICAL(&g_lock);
}

bool getPeerService(uint16_t conn, uint16_t* start, uint16_t* end) {
    bool found = false;
    portENTER_CRITICAL(&g_lock);
    Peer* peer = findPeerLocked(conn);
    if (peer != nullptr && peer->svcStart != 0 && peer->svcEnd >= peer->svcStart) {
        *start = peer->svcStart;
        *end = peer->svcEnd;
        found = true;
    }
    portEXIT_CRITICAL(&g_lock);
    return found;
}

void setPeerChr(uint16_t conn, uint16_t chr) {
    portENTER_CRITICAL(&g_lock);
    Peer* peer = findPeerLocked(conn);
    if (peer != nullptr) {
        peer->chr = chr;
    }
    portEXIT_CRITICAL(&g_lock);
}

bool getPeerChr(uint16_t conn, uint16_t* chr) {
    bool found = false;
    portENTER_CRITICAL(&g_lock);
    Peer* peer = findPeerLocked(conn);
    if (peer != nullptr && peer->chr != 0) {
        *chr = peer->chr;
        found = true;
    }
    portEXIT_CRITICAL(&g_lock);
    return found;
}

void markPeerReady(uint16_t conn) {
    portENTER_CRITICAL(&g_lock);
    Peer* peer = findPeerLocked(conn);
    if (peer != nullptr) {
        peer->ready = true;
        peer->subscribed = true;  // we wrote the remote CCCD
    }
    portEXIT_CRITICAL(&g_lock);
}

void requestRestart(bool adv, bool scan) {
    portENTER_CRITICAL(&g_lock);
    g_needAdv = g_needAdv || adv;
    g_needScan = g_needScan || scan;
    portEXIT_CRITICAL(&g_lock);
    if (g_restartTimer != nullptr) {
        xTimerStart(g_restartTimer, 0);
    }
}

void restartTimerCb(TimerHandle_t timer) {
    (void)timer;
    if (!g_running || g_restartLock == nullptr) {
        return;
    }
    if (xSemaphoreTake(g_restartLock, portMAX_DELAY) != pdTRUE) {
        return;
    }
    if (!g_running) {  // transportStop() won the race
        xSemaphoreGive(g_restartLock);
        return;
    }
    bool adv = false;
    bool scan = false;
    portENTER_CRITICAL(&g_lock);
    adv = g_needAdv;
    scan = g_needScan;
    g_needAdv = false;
    g_needScan = false;
    portEXIT_CRITICAL(&g_lock);
    if (adv) {
        startAdvertising();
    }
    if (scan) {
        startScan();
    }
    xSemaphoreGive(g_restartLock);
}

bool startAdvertising(void) {
    if (!g_running || !g_synced) {
        return false;
    }
    if (ble_gap_adv_active()) {
        return true;
    }
    bool full = false;
    portENTER_CRITICAL(&g_lock);
    full = peerCountLocked() >= kMaxPeers;
    portEXIT_CRITICAL(&g_lock);
    if (full) {
        return false;  // disconnect schedules a new advertising start
    }

    // Primary AD: flags + complete 128-bit service UUID (21 bytes, legacy max
    // 31). NimBLE stores 128-bit UUIDs little-endian, as they go on air.
    uint8_t adv[21] = {0x02, 0x01, 0x06, 0x11, 0x07};
    std::memcpy(adv + 5, g_svcUuid.u128.value, 16);
    int rc = ble_gap_adv_set_data(adv, sizeof(adv));
    if (rc != 0) {
        ESP_LOGW(kTag, "adv data rc=%d", rc);
        return false;
    }

    // Scan response: service data 0x21 + UUID + 8-byte peer ID, come l'app
    // Android. Senza peer ID l'app può aprire e chiudere subito la connessione.
    uint8_t rsp[26] = {0x19, 0x21};
    std::memcpy(rsp + 2, g_svcUuid.u128.value, 16);
    size_t rspLen = 18;
    portENTER_CRITICAL(&g_lock);
    if (g_scanPeerIdValid) {
        std::memcpy(rsp + 18, g_scanPeerId, 8);
        rspLen = sizeof(rsp);
    }
    portEXIT_CRITICAL(&g_lock);
    rsp[0] = static_cast<uint8_t>(rspLen - 1);
    rc = ble_gap_adv_rsp_set_data(rsp, rspLen);
    if (rc != 0) {
        ESP_LOGW(kTag, "scan rsp rc=%d", rc);  // primary AD still advertises us
    }

    struct ble_gap_adv_params params = {};
    params.conn_mode = BLE_GAP_CONN_MODE_UND;
    params.disc_mode = BLE_GAP_DISC_MODE_GEN;
    params.itvl_min = kAdvItvlMin;
    params.itvl_max = kAdvItvlMax;
    rc = ble_gap_adv_start(g_ownAddrType, nullptr, BLE_HS_FOREVER, &params,
                           gapEvent, nullptr);
    if (rc != 0) {
        ESP_LOGW(kTag, "adv start rc=%d", rc);
        return false;
    }
    return true;
}

void startScan(void) {
    if (!kEnableCentralRole) {
        return;
    }
    if (!g_running || !g_synced || g_connecting) {
        return;
    }
    if (ble_gap_disc_active()) {
        return;
    }
    bool full = false;
    portENTER_CRITICAL(&g_lock);
    full = peerCountLocked() >= kMaxPeers;
    portEXIT_CRITICAL(&g_lock);
    if (full) {
        return;  // disconnect schedules a new scan
    }

    struct ble_gap_disc_params params = {};
    params.itvl = kScanItvl;
    params.window = kScanWindow;
    params.passive = 0;           // active: scan response carries service data
    params.filter_duplicates = 1; // per-MAC dedupe in the controller
    const int rc = ble_gap_disc(g_ownAddrType, BLE_HS_FOREVER, &params,
                                gapEvent, nullptr);
    if (rc != 0 && rc != BLE_HS_EALREADY) {
        ESP_LOGW(kTag, "scan rc=%d", rc);
    }
}

void failPeer(uint16_t conn, const char* why) {
    ESP_LOGW(kTag, "peer 0x%04x: %s", conn, why);
    ble_gap_terminate(conn, BLE_ERR_REM_USER_CONN_TERM);
}

int gattAccess(uint16_t conn_handle, uint16_t attr_handle,
               struct ble_gatt_access_ctxt* ctxt, void* arg) {
    (void)conn_handle;
    (void)attr_handle;
    (void)arg;
    if (ctxt == nullptr) {
        return BLE_ATT_ERR_UNLIKELY;
    }
    switch (ctxt->op) {
        case BLE_GATT_ACCESS_OP_READ_CHR:
            return 0;  // write/notify characteristic: empty read
        case BLE_GATT_ACCESS_OP_WRITE_CHR: {
            const uint16_t len = static_cast<uint16_t>(OS_MBUF_PKTLEN(ctxt->om));
            if (len == 0 || len > sizeof(g_rxBuf)) {
                ESP_LOGW(kTag, "write scartata: %u byte", static_cast<unsigned>(len));
                return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
            }
            // Logging every 504-byte write on the NimBLE host task costs ~4 ms
            // per packet and stalls the RX path during image bursts.
            ESP_LOGD(kTag, "write 0x%04x %u byte", conn_handle,
                     static_cast<unsigned>(len));
            if (os_mbuf_copydata(ctxt->om, 0, len, g_rxBuf) != 0) {
                return BLE_ATT_ERR_UNLIKELY;
            }
            PacketCallback cb = nullptr;
            portENTER_CRITICAL(&g_lock);
            cb = g_callback;
            portEXIT_CRITICAL(&g_lock);
            if (cb != nullptr) {
                cb(g_rxBuf, len);
            }
            return 0;
        }
        default:
            return BLE_ATT_ERR_REQ_NOT_SUPPORTED;
    }
}

void buildGattDefs(void) {
    std::memset(g_chrDefs, 0, sizeof(g_chrDefs));
    std::memset(g_svcDefs, 0, sizeof(g_svcDefs));
    g_chrDefs[0].uuid = &g_chrUuid.u;
    g_chrDefs[0].access_cb = gattAccess;
    g_chrDefs[0].flags = BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_WRITE |
                         BLE_GATT_CHR_F_WRITE_NO_RSP | BLE_GATT_CHR_F_NOTIFY;
    g_chrDefs[0].val_handle = &g_chrValHandle;
    g_svcDefs[0].type = BLE_GATT_SVC_TYPE_PRIMARY;
    g_svcDefs[0].uuid = &g_svcUuid.u;
    g_svcDefs[0].characteristics = g_chrDefs;
    // g_svcDefs[1].type == 0 terminates the array.
}

int onMtu(uint16_t conn_handle, const struct ble_gatt_error* error,
          uint16_t mtu, void* arg) {
    (void)mtu;
    (void)arg;
    if (error->status != 0) {
        ESP_LOGW(kTag, "mtu 0x%04x rc=%d", conn_handle, error->status);
    }
    startDiscovery(conn_handle);
    return 0;
}

// Forward declarations for the discovery chain.
int onService(uint16_t conn_handle, const struct ble_gatt_error* error,
              const struct ble_gatt_svc* service, void* arg);
int onChr(uint16_t conn_handle, const struct ble_gatt_error* error,
          const struct ble_gatt_chr* chr, void* arg);
int onCccd(uint16_t conn_handle, const struct ble_gatt_error* error,
           struct ble_gatt_attr* attr, void* arg);

void startDiscovery(uint16_t conn_handle) {
    const int rc = ble_gattc_disc_svc_by_uuid(conn_handle, &g_svcUuid.u,
                                              onService, nullptr);
    if (rc != 0) {
        failPeer(conn_handle, "service discovery non avviata");
    }
}

int onCccd(uint16_t conn_handle, const struct ble_gatt_error* error,
           struct ble_gatt_attr* attr, void* arg) {
    (void)attr;
    (void)arg;
    if (error->status == 0) {
        markPeerReady(conn_handle);
        ESP_LOGI(kTag, "peer 0x%04x pronto", conn_handle);
    } else {
        failPeer(conn_handle, "CCCD write fallita");
    }
    return 0;
}

int onChr(uint16_t conn_handle, const struct ble_gatt_error* error,
          const struct ble_gatt_chr* chr, void* arg) {
    (void)arg;
    if (error->status == 0 && chr != nullptr) {
        setPeerChr(conn_handle, chr->val_handle);
        return 0;
    }
    if (error->status == BLE_HS_EDONE) {
        uint16_t chrHandle = 0;
        if (!getPeerChr(conn_handle, &chrHandle)) {
            failPeer(conn_handle, "characteristic assente");
            return 0;
        }
        // Official service has exactly one descriptor: the CCCD, immediately
        // after the value handle (same assumption as the Zephyr port).
        const uint8_t enable[2] = {0x01, 0x00};
        const int rc = ble_gattc_write_flat(conn_handle, chrHandle + 1, enable,
                                            sizeof(enable), onCccd, nullptr);
        if (rc != 0) {
            failPeer(conn_handle, "CCCD write non avviata");
        }
        return 0;
    }
    failPeer(conn_handle, "characteristic discovery fallita");
    return 0;
}

int onService(uint16_t conn_handle, const struct ble_gatt_error* error,
              const struct ble_gatt_svc* service, void* arg) {
    (void)arg;
    if (error->status == 0 && service != nullptr) {
        setPeerService(conn_handle, service->start_handle, service->end_handle);
        return 0;
    }
    if (error->status == BLE_HS_EDONE) {
        uint16_t start = 0;
        uint16_t end = 0;
        if (!getPeerService(conn_handle, &start, &end)) {
            failPeer(conn_handle, "service BitChat assente");
            return 0;
        }
        const int rc = ble_gattc_disc_chrs_by_uuid(
            conn_handle, start, end, &g_chrUuid.u, onChr, nullptr);
        if (rc != 0) {
            failPeer(conn_handle, "characteristic discovery non avviata");
        }
        return 0;
    }
    failPeer(conn_handle, "service discovery fallita");
    return 0;
}

void handleDisc(const struct ble_gap_disc_desc* disc) {
    if (disc == nullptr || disc->data == nullptr) {
        return;
    }
    if (disc->event_type != BLE_HCI_ADV_RPT_EVTYPE_ADV_IND) {
        return;
    }
    if (std::memcmp(disc->addr.val, g_selfAddr, sizeof(g_selfAddr)) == 0) {
        return;  // our own advertisement
    }

    struct ble_hs_adv_fields fields = {};
    if (ble_hs_adv_parse_fields(&fields, disc->data, disc->length_data) != 0) {
        return;
    }
    bool match = false;
    for (uint8_t i = 0; i < fields.num_uuids128; ++i) {
        if (std::memcmp(fields.uuids128[i].value, g_svcUuid.u128.value, 16) == 0) {
            match = true;
            break;
        }
    }
    if (!match) {
        return;
    }

    // Both sides advertise and scan. Only the device with the lower advertised
    // address initiates, otherwise both would create a link at the same time.
    // The peer applies the mirrored rule, so exactly one connects.
    if (g_selfAddrValid &&
        std::memcmp(disc->addr.val, g_selfAddr, sizeof(g_selfAddr)) > 0) {
        return;
    }

    const uint32_t now = static_cast<uint32_t>(pdTICKS_TO_MS(xTaskGetTickCount()));
    bool skip = false;
    portENTER_CRITICAL(&g_lock);
    skip = g_connecting || peerCountLocked() >= kMaxPeers ||
           addressConnectedLocked(disc->addr.val);
    portEXIT_CRITICAL(&g_lock);
    if (skip) {
        return;
    }
    if (g_lastAttemptValid && now - g_lastAttemptMs < kSamePeerRetryMs &&
        std::memcmp(g_lastAttemptAddr, disc->addr.val, 6) == 0) {
        return;  // recent failed attempt, do not hammer the peer
    }

    std::memcpy(g_lastAttemptAddr, disc->addr.val, sizeof(g_lastAttemptAddr));
    g_lastAttemptValid = true;
    g_lastAttemptMs = now;
    std::memcpy(g_attemptAddr, disc->addr.val, sizeof(g_attemptAddr));
    g_attemptValid = true;
    g_connecting = true;

    // NimBLE cannot initiate a connection while scanning (unless the host is
    // built with BLE_HOST_ALLOW_CONNECT_WITH_SCAN). Scan resumes on connect
    // completion; ble_gap_disc_cancel() is async, as in the IDF blecent demo.
    ble_gap_disc_cancel();
    const int rc = ble_gap_connect(g_ownAddrType, &disc->addr, kConnectTimeoutMs,
                                   nullptr, gapEvent, nullptr);
    if (rc != 0) {
        g_connecting = false;
        g_attemptValid = false;
        ESP_LOGW(kTag, "connect rc=%d", rc);
        requestRestart(false, true);
    } else {
        ESP_LOGI(kTag, "connect -> %02x:%02x:%02x:%02x:%02x:%02x",
                 disc->addr.val[5], disc->addr.val[4], disc->addr.val[3],
                 disc->addr.val[2], disc->addr.val[1], disc->addr.val[0]);
    }
}

void handleConnect(const struct ble_gap_event* event) {
    const uint16_t connHandle = event->connect.conn_handle;
    if (event->connect.status != 0) {
        // Only our own connect attempts report a failure here.
        g_connecting = false;
        g_attemptValid = false;
        ESP_LOGW(kTag, "connect fallita: %d", event->connect.status);
        requestRestart(false, true);
        return;
    }

    struct ble_gap_conn_desc desc = {};
    if (ble_gap_conn_find(connHandle, &desc) != 0) {
        g_connecting = false;
        g_attemptValid = false;
        ble_gap_terminate(connHandle, BLE_ERR_REM_USER_CONN_TERM);
        requestRestart(true, true);
        return;
    }

    const bool central = desc.role == BLE_GAP_ROLE_MASTER;
    uint8_t addr[6] = {};
    if (central) {
        // Our connect procedure finished; scan can resume.
        g_connecting = false;
        if (g_attemptValid) {
            std::memcpy(addr, g_attemptAddr, sizeof(addr));
        } else {
            std::memcpy(addr, desc.peer_id_addr.val, sizeof(addr));
        }
        g_attemptValid = false;
    } else {
        // Incoming link: a central connect attempt may still be in flight, so
        // leave g_connecting/g_attemptValid alone.
        std::memcpy(addr, desc.peer_id_addr.val, sizeof(addr));
    }

    if (!addPeer(connHandle, central, addr)) {
        ESP_LOGW(kTag, "peer pieno, chiudo 0x%04x", connHandle);
        ble_gap_terminate(connHandle, BLE_ERR_REM_USER_CONN_TERM);
        return;
    }

    ESP_LOGI(kTag,
             "connesso 0x%04x (%s) id=%02x:%02x:%02x:%02x:%02x:%02x ota=%02x:%02x:%02x:%02x:%02x:%02x itvl=%u lat=%u timeout=%u",
             connHandle, central ? "centrale" : "periferica",
             desc.peer_id_addr.val[5], desc.peer_id_addr.val[4], desc.peer_id_addr.val[3],
             desc.peer_id_addr.val[2], desc.peer_id_addr.val[1], desc.peer_id_addr.val[0],
             desc.peer_ota_addr.val[5], desc.peer_ota_addr.val[4], desc.peer_ota_addr.val[3],
             desc.peer_ota_addr.val[2], desc.peer_ota_addr.val[1], desc.peer_ota_addr.val[0],
             static_cast<unsigned>(desc.conn_itvl),
             static_cast<unsigned>(desc.conn_latency),
             static_cast<unsigned>(desc.supervision_timeout));
    if (!central) {
        // A 7.5 ms central (Windows) delivers image fragments in bursts that
        // overflow the RX ring; ask for 30 ms like iOS.
        struct ble_gap_upd_params params = {};
        params.itvl_min = 24;
        params.itvl_max = 24;
        params.latency = 0;
        params.supervision_timeout = 400;
        const int urc = ble_gap_update_params(connHandle, &params);
        ESP_LOGI(kTag, "conn update rc=%d", urc);
    }
    if (central) {
        const int rc = ble_gattc_exchange_mtu(connHandle, onMtu, nullptr);
        if (rc != 0) {
            ESP_LOGW(kTag, "mtu exchange rc=%d", rc);
            startDiscovery(connHandle);
        }
        // Scan was cancelled before the outgoing connect: resume it.
        requestRestart(false, true);
    } else {
        // Serving a peer keeps the GATT database busy; advertising stays active
        // for the remaining slots (no restart needed).
        requestRestart(true, false);
    }
}

int gapEvent(struct ble_gap_event* event, void* arg) {
    (void)arg;
    switch (event->type) {
        case BLE_GAP_EVENT_CONNECT:
            handleConnect(event);
            return 0;
        case BLE_GAP_EVENT_DISCONNECT:
            removePeer(event->disconnect.conn.conn_handle);
            ESP_LOGI(kTag, "disconnesso 0x%04x (reason %d itvl=%u lat=%u timeout=%u)",
                     event->disconnect.conn.conn_handle, event->disconnect.reason,
                     static_cast<unsigned>(event->disconnect.conn.conn_itvl),
                     static_cast<unsigned>(event->disconnect.conn.conn_latency),
                     static_cast<unsigned>(event->disconnect.conn.supervision_timeout));
            requestRestart(true, true);
            return 0;
        case BLE_GAP_EVENT_DISC:
            handleDisc(&event->disc);
            return 0;
        case BLE_GAP_EVENT_DISC_COMPLETE:
            // Duration is FOREVER; if the controller stopped the scan, rearm.
            if (!g_connecting) {
                requestRestart(false, true);
            }
            return 0;
        case BLE_GAP_EVENT_ADV_COMPLETE:
            // Restart in the timer task: NimBLE forbids stop/start from the
            // host task context.
            if (g_running) {
                requestRestart(true, false);
            }
            return 0;
        case BLE_GAP_EVENT_SUBSCRIBE:
            ESP_LOGI(kTag, "subscribe 0x%04x attr=%u notify=%d",
                     event->subscribe.conn_handle,
                     static_cast<unsigned>(event->subscribe.attr_handle),
                     event->subscribe.cur_notify != 0 ? 1 : 0);
            if (event->subscribe.attr_handle == g_chrValHandle) {
                setPeerSubscribed(event->subscribe.conn_handle,
                                  event->subscribe.cur_notify != 0);
            }
            return 0;
        case BLE_GAP_EVENT_NOTIFY_RX: {
            uint16_t chr = 0;
            if (!getPeerChr(event->notify_rx.conn_handle, &chr) ||
                event->notify_rx.attr_handle != chr) {
                return 0;
            }
            const uint16_t len =
                static_cast<uint16_t>(OS_MBUF_PKTLEN(event->notify_rx.om));
            if (len == 0 || len > sizeof(g_rxBuf)) {
                return 0;
            }
            if (os_mbuf_copydata(event->notify_rx.om, 0, len, g_rxBuf) != 0) {
                return 0;
            }
            PacketCallback cb = nullptr;
            portENTER_CRITICAL(&g_lock);
            cb = g_callback;
            portEXIT_CRITICAL(&g_lock);
            if (cb != nullptr) {
                cb(g_rxBuf, len);
            }
            return 0;
        }
        case BLE_GAP_EVENT_MTU:
            ESP_LOGI(kTag, "mtu 0x%04x = %u", event->mtu.conn_handle,
                     static_cast<unsigned>(event->mtu.value));
            return 0;
        default:
            return 0;
    }
}

void hostReset(int reason) {
    g_synced = false;
    g_selfAddrValid = false;
    g_connecting = false;
    g_attemptValid = false;
    portENTER_CRITICAL(&g_lock);
    for (Peer& peer : g_peers) {
        clearPeer(&peer);
    }
    portEXIT_CRITICAL(&g_lock);
    ESP_LOGW(kTag, "host reset, reason=%d", reason);
}

void hostSync(void) {
    int rc = ble_hs_util_ensure_addr(0);
    if (rc != 0) {
        ESP_LOGE(kTag, "no BLE address rc=%d", rc);
        return;
    }
    rc = ble_hs_id_infer_auto(0, &g_ownAddrType);
    if (rc != 0) {
        ESP_LOGE(kTag, "addr type rc=%d", rc);
        return;
    }
    // Address cache-buster: iOS caches the GATT DB per peripheral address. With
    // the public MAC, a phone that saw an older/empty DB keeps using the cache
    // (connect -> discover from cache -> no BitChat service -> disconnect 0x13).
    // A stable random-static address derived from the peer ID forces a fresh
    // discovery while keeping the identity consistent across reboots.
    if (g_scanPeerIdValid) {
        ble_addr_t rnd = {};
        std::memcpy(rnd.val, g_scanPeerId, sizeof(rnd.val));
        rnd.val[5] = static_cast<uint8_t>((rnd.val[5] & 0x3f) | 0xc0);
        rnd.type = BLE_ADDR_RANDOM;
        const int rndRc = ble_hs_id_set_rnd(rnd.val);
        if (rndRc == 0) {
            g_ownAddrType = BLE_OWN_ADDR_RANDOM;
            ESP_LOGI(kTag, "BLE addr %02x:%02x:%02x:%02x:%02x:%02x (random static)",
                     rnd.val[5], rnd.val[4], rnd.val[3], rnd.val[2], rnd.val[1],
                     rnd.val[0]);
        } else {
            ESP_LOGW(kTag, "random addr rc=%d", rndRc);
        }
    }
    std::memset(g_selfAddr, 0, sizeof(g_selfAddr));
    const uint8_t idType =
        (g_ownAddrType == BLE_OWN_ADDR_RANDOM ||
         g_ownAddrType == BLE_OWN_ADDR_RPA_RANDOM_DEFAULT)
            ? BLE_ADDR_RANDOM
            : BLE_ADDR_PUBLIC;
    if (ble_hs_id_copy_addr(idType, g_selfAddr, nullptr) != 0) {
        g_selfAddrValid = false;
        ESP_LOGW(kTag, "self address non disponibile");
    } else {
        g_selfAddrValid = true;
    }
    g_synced = true;
    requestRestart(true, true);
}

void hostTask(void* param) {
    (void)param;
    nimble_port_run();
    nimble_port_freertos_deinit();
}

bool initUuids(void) {
    if (ble_uuid_from_str(&g_svcUuid, kServiceUuidStr) != 0 ||
        ble_uuid_from_str(&g_chrUuid, kCharUuidStr) != 0) {
        return false;
    }
    return g_svcUuid.u.type == BLE_UUID_TYPE_128 &&
           g_chrUuid.u.type == BLE_UUID_TYPE_128;
}

bool waitSynced(uint32_t timeoutMs) {
    const TickType_t start = xTaskGetTickCount();
    while (!g_synced && pdTICKS_TO_MS(xTaskGetTickCount() - start) < timeoutMs) {
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    return g_synced;
}

void clearPeers(void) {
    portENTER_CRITICAL(&g_lock);
    for (Peer& peer : g_peers) {
        clearPeer(&peer);
    }
    portEXIT_CRITICAL(&g_lock);
}

}  // namespace

void transportSetPeerId(const uint8_t peerId[8]) {
    if (peerId == nullptr) {
        return;
    }
    portENTER_CRITICAL(&g_lock);
    std::memcpy(g_scanPeerId, peerId, 8);
    g_scanPeerIdValid = true;
    portEXIT_CRITICAL(&g_lock);
    if (g_running) {
        requestRestart(true, false);
    }
}

bool transportStart(PacketCallback callback) {
    if (g_running) {
        portENTER_CRITICAL(&g_lock);
        g_callback = callback;
        portEXIT_CRITICAL(&g_lock);
        return true;
    }
    if (g_hostInited) {
        ESP_LOGW(kTag, "host ancora inizializzato");
        return false;
    }

    if (!initUuids()) {
        ESP_LOGE(kTag, "UUID non validi");
        return false;
    }

    const esp_err_t err = nimble_port_init();
    if (err != ESP_OK) {
        ESP_LOGE(kTag, "nimble_port_init rc=%d", err);
        return false;
    }
    g_hostInited = true;

    ble_hs_cfg.reset_cb = hostReset;
    ble_hs_cfg.sync_cb = hostSync;
    ble_svc_gap_init();
    ble_svc_gatt_init();

    int rc = ble_svc_gap_device_name_set(kDeviceName);
    if (rc != 0) {
        ESP_LOGW(kTag, "device name rc=%d", rc);
    }
    // sdkconfig default is 256; BitChat padded packets need 517.
    rc = ble_att_set_preferred_mtu(kPreferredMtu);
    if (rc != 0) {
        ESP_LOGW(kTag, "preferred mtu rc=%d", rc);
    }

    buildGattDefs();
    rc = ble_gatts_count_cfg(g_svcDefs);
    if (rc == 0) {
        rc = ble_gatts_add_svcs(g_svcDefs);
    }
    if (rc != 0) {
        ESP_LOGE(kTag, "GATT service rc=%d", rc);
        nimble_port_deinit();
        g_hostInited = false;
        return false;
    }

    if (g_restartTimer == nullptr) {
        g_restartTimer = xTimerCreate("bt restart", pdMS_TO_TICKS(kRestartDelayMs),
                                      pdFALSE, nullptr, restartTimerCb);
    }
    if (g_restartLock == nullptr) {
        g_restartLock = xSemaphoreCreateMutex();
    }
    if (g_restartTimer == nullptr || g_restartLock == nullptr) {
        ESP_LOGE(kTag, "restart timer/mutex non creati");
        nimble_port_deinit();
        g_hostInited = false;
        return false;
    }

    portENTER_CRITICAL(&g_lock);
    g_callback = callback;
    portEXIT_CRITICAL(&g_lock);
    clearPeers();
    g_attemptValid = false;
    g_lastAttemptValid = false;
    g_connecting = false;
    g_synced = false;
    g_selfAddrValid = false;
    g_running = true;

    nimble_port_freertos_init(hostTask);
    if (!waitSynced(2000)) {
        ESP_LOGE(kTag, "host non sincronizzato");
        transportStop();
        return false;
    }
    ESP_LOGI(kTag, "pronto");
    return true;
}

void transportStop(void) {
    if (!g_running && !g_hostInited) {
        return;
    }
    g_running = false;
    portENTER_CRITICAL(&g_lock);
    g_callback = nullptr;
    portEXIT_CRITICAL(&g_lock);

    // Serialize with a timer callback that may already be running, then stop
    // future expirations. The timer itself is kept for the next session.
    if (g_restartLock != nullptr) {
        xSemaphoreTake(g_restartLock, portMAX_DELAY);
    }
    if (g_restartTimer != nullptr) {
        xTimerStop(g_restartTimer, 0);
    }
    if (g_restartLock != nullptr) {
        xSemaphoreGive(g_restartLock);
    }

    if (g_hostInited && g_synced) {
        ble_gap_disc_cancel();
        ble_gap_adv_stop();
        if (g_connecting) {
            ble_gap_conn_cancel();
        }
        uint16_t handles[kMaxPeers] = {};
        size_t count = 0;
        portENTER_CRITICAL(&g_lock);
        for (const Peer& peer : g_peers) {
            if (peer.conn != BLE_HS_CONN_HANDLE_NONE && count < kMaxPeers) {
                handles[count++] = peer.conn;
            }
        }
        portEXIT_CRITICAL(&g_lock);
        for (size_t i = 0; i < count; ++i) {
            ble_gap_terminate(handles[i], BLE_ERR_REM_USER_CONN_TERM);
        }
    }
    vTaskDelay(pdMS_TO_TICKS(50));

    if (g_hostInited) {
        const int rc = nimble_port_stop();
        if (rc == 0 || rc == BLE_HS_EALREADY) {
            const esp_err_t err = nimble_port_deinit();
            if (err == ESP_OK) {
                g_hostInited = false;
            } else {
                ESP_LOGE(kTag, "nimble_port_deinit rc=%d", err);
            }
        } else {
            ESP_LOGE(kTag, "nimble_port_stop rc=%d", rc);
        }
    }

    g_synced = false;
    g_connecting = false;
    g_attemptValid = false;
    g_selfAddrValid = false;
    clearPeers();
    ESP_LOGI(kTag, "fermo");
}

bool transportRunning(void) { return g_running; }

int transportSend(const uint8_t* data, size_t len) {
    if (!g_running || data == nullptr || len == 0) {
        return 0;
    }
    if (len > kMaxSend) {
        ESP_LOGW(kTag, "TX scartato: %u byte", static_cast<unsigned>(len));
        return 0;
    }

    struct Target {
        uint16_t conn;
        uint16_t chr;
        bool central;
        bool subscribed;
    };
    Target targets[kMaxPeers];
    size_t count = 0;
    portENTER_CRITICAL(&g_lock);
    for (const Peer& peer : g_peers) {
        if (peer.conn != BLE_HS_CONN_HANDLE_NONE && peer.ready && count < kMaxPeers) {
            targets[count++] = {peer.conn, peer.chr, peer.central, peer.subscribed};
        }
    }
    portEXIT_CRITICAL(&g_lock);

    int sent = 0;
    for (size_t i = 0; i < count; ++i) {
        const Target& target = targets[i];
        if (!target.central && !target.subscribed) {
            continue;
        }
        const uint16_t mtu = ble_att_mtu(target.conn);
        if (mtu < 23 || len + 3 > mtu) {
            ESP_LOGW(kTag, "0x%04x: %u byte, MTU %u", target.conn,
                     static_cast<unsigned>(len), static_cast<unsigned>(mtu));
            continue;
        }
        if (target.central) {
            if (target.chr != 0 &&
                ble_gattc_write_no_rsp_flat(target.conn, target.chr, data,
                                            static_cast<uint16_t>(len)) == 0) {
                ++sent;
            }
        } else {
            struct os_mbuf* om =
                ble_hs_mbuf_from_flat(data, static_cast<uint16_t>(len));
            if (om == nullptr) {
                ESP_LOGW(kTag, "0x%04x: mbuf esauriti", target.conn);
                continue;
            }
            if (ble_gatts_notify_custom(target.conn, g_chrValHandle, om) == 0) {
                ++sent;
            }
        }
    }
    return sent;
}

int transportPeerCount(void) {
    portENTER_CRITICAL(&g_lock);
    const size_t count = peerCountLocked();
    portEXIT_CRITICAL(&g_lock);
    return static_cast<int>(count);
}

bool transportHasSubscriber(void) {
    bool found = false;
    portENTER_CRITICAL(&g_lock);
    for (const Peer& peer : g_peers) {
        if (peer.conn != BLE_HS_CONN_HANDLE_NONE && peer.subscribed) {
            found = true;
            break;
        }
    }
    portEXIT_CRITICAL(&g_lock);
    return found;
}

}  // namespace orbit_bitchat
