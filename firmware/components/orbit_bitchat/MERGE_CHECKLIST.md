> **Stato: design storico.** Implementazione e stato reale: `README.md` e `src/`. Il merge descritto qui è già avvenuto; le voci ancora `[ ]` non sono lo stato attuale.

# MERGE_CHECKLIST — orbit_bitchat

Piano di coesione e merge del componente BitChat. **Sola lettura**: questo ruolo
non modifica `src/`, `include/`, `CMakeLists.txt`, non compila, non flasha e non
apre COM5.

- Autore: Culli (coesione/merge)
- Data: 2026-12-06, verificato alle 21:50
- Sorgente: `C:\Users\utente\Desktop\opencode\orbit-wt-mascot\firmware\components\orbit_bitchat`
- Repo di integrazione: `C:\Users\utente\Desktop\opencode\cardputer\orbit-wt-mascot` (branch corrente `feat/usb-store`)
- Bersaglio: ESP32-S3FN8, 8 MB flash, 512 KB SRAM, **senza PSRAM**, ESP-IDF 5.4, C++17

Nota: durante la review sono arrivati in sequenza i file di Micael
(`BitchatProtocol.cpp`, `puff`, `CONTROL_PROTOCOL.md`, test host) e di Jonni
(`BitchatBle.cpp`). Questa versione descrive lo stato reale, non lo snapshot
iniziale. I file sono cambiati mentre scrivevo: ricontrollare i timestamp prima
del merge.

Legenda: `[ ]` da verificare · `[x]` verificato · `[!]` bloccante per il merge.

---

## 0. Snapshot reale del componente

Presenti:

| File | Stato |
|---|---|
| `CMakeLists.txt` | presente; **non elenca `third_party/puff.c`** |
| `README.md` | presente, **stale**: descrive padding del filo, `BitchatTransport.*`, scan response con peer ID |
| `CONTROL_PROTOCOL.md` | presente, 507 righe: specifica di controllo con fonti/commit |
| `include/orbit_bitchat/Bitchat.h` | presente, solo `runMenu()` |
| `include/orbit_bitchat/BitchatProtocol.h` | presente; `kMaxText=80`, `clockSynced()` |
| `include/orbit_bitchat/BitchatTransport.h` | presente |
| `src/BitchatProtocol.cpp` | presente, ~810 righe; H5/P7 corretti, puff per DEFLATE |
| `src/BitchatBle.cpp` | presente, ~1000 righe: NimBLE GATT/adv/scan |
| `src/BitchatUi.cpp` | presente, 420 righe; **stale** su `kMaxText=80` e clock |
| `third_party/tweetnacl.c/.h` | presenti, senza notice di licenza |
| `third_party/puff.c/.h` | presenti, licenza zlib-style in `puff.h` |
| `tests/protocol_host.cpp`, `tests/nacl_host.cpp` | presenti |
| `tests/verify_packet.py`, `tests/run_host_test.ps1` | presenti |
| `tests/HARDWARE_TEST.md`, `tests/packet_cases.md` | presenti |

Problemi immediati:

- [!] `CMakeLists.txt` non compila `third_party/puff.c`: `BitchatProtocol.cpp`
      chiama `puff()` per DEFLATE, quindi il link firmware fallisce con
      undefined reference. I test host compilano `puff.c` a parte, quindi non
      se ne accorgono.
- [!] `CMakeLists.txt` non ha `esp_timer` nei `REQUIRES`, benché
      `BitchatProtocol.cpp` includa `<esp_timer.h>`; oggi passa solo per
      transitività da `orbit_ui`.
- `third_party/TWEETNACL-LICENSE.txt` manca.
- `tests/__pycache__/verify_packet.cpython-314.pyc` e `puff.o` nella radice del
      componente sono artefatti generati dai test host: vanno rimossi.
- `README.md`, `tests/HARDWARE_TEST.md` e le checkbox di
      `CONTROL_PROTOCOL.md` non sono allineati al codice finale.
- Integrazione in `orbit_app`, `sdkconfig.defaults`, README root,
      `COSA-NON-FATTO.md`: non ancora fatta.

---

## 1. Licenze e provenienza

- [x] Licenza del progetto verificata: `LICENSE` è **AGPL-3.0**, non GPLv3.
      Il README root §Licenza lo dice esplicitamente.
- [!] Il brief parla di “progetto GPLv3”: è un refuso. **Non cambiare `LICENSE`**.
      Se il requisito contrattuale fosse davvero GPLv3, la decisione è del lead
      e va presa prima del merge.
- [ ] `README.md` del componente: aggiungere una sezione **Licenza** con
      AGPL-3.0 e le attribuzioni sotto.
- [ ] TweetNaCl: è **public domain**. Questa copia non ha il notice originale:
      aggiungere `third_party/TWEETNACL-LICENSE.txt` con autori
      (Bernstein, van Gastel, Janssen, Lange, Schwabe, Wilcox-O'Hearn),
      URL `https://tweetnacl.cr.yp.to/` e la frase “public domain”.
- [ ] `puff.c/h`: è **zlib-style** (Mark Adler, 2002-2013), compatibile con
      AGPL-3.0. Il notice è già in `puff.h`/`puff.c`; riportare l'attribuzione
      nel README del componente e nel README root.
- [ ] BitChat: registrare **repo, tag/commit e file** da cui è stato derivato il
      protocollo. `CONTROL_PROTOCOL.md` righe 14-27 hanno già i commit:
      riportarli anche nel README. La app iOS
      `permissionlesstech/bitchat` è Unlicense/public domain;
      `bitchat-android` è GPL-3.0. Se è stato copiato codice Android, conservare
      i notice GPL-3.0: la combinazione con AGPL-3.0 è ammessa (AGPLv3 §13),
      ma il file deve restare attribuito.
- [ ] `tests/verify_packet.py` e `tests/packet_cases.md`: se derivati dai test
      vector ufficiali, aggiungere l'attribuzione; `packet_cases.md` dice che
      sono costruiti in casa, quindi va bene, ma va scritto anche nel README.
- [ ] Nessun codice con licenza incompatibile o sconosciuta. Verificare anche
      eventuali snippet presi da fork/port (MeshCore, bitchat-web, ecc.).
- [ ] README root §Licenza: aggiungere TweetNaCl (public domain), puff
      (zlib-style) e la sorgente BitChat.
- [ ] Nessuna modifica a `third_party/*` oltre agli header di licenza: i file
      devono restare riconoscibili come upstream.

---

## 2. Struttura file attesa e responsabilità

```
firmware/components/orbit_bitchat/
├── CMakeLists.txt
├── README.md
├── MERGE_CHECKLIST.md              # questo file (documentazione)
├── CONTROL_PROTOCOL.md             # specifica di controllo (Micael)
├── include/orbit_bitchat/
│   ├── Bitchat.h                   # unica API pubblica: runMenu()
│   ├── BitchatProtocol.h           # identità, packet, TLV, firma, clock
│   └── BitchatTransport.h          # NimBLE GATT/adv/scan, callback
├── src/
│   ├── BitchatProtocol.cpp
│   ├── BitchatBle.cpp              # transport NimBLE (Jonni)
│   └── BitchatUi.cpp
├── tests/
│   ├── protocol_host.cpp
│   ├── nacl_host.cpp
│   ├── verify_packet.py
│   ├── run_host_test.ps1
│   ├── HARDWARE_TEST.md
│   ├── packet_cases.md
│   └── stubs/
└── third_party/
    ├── tweetnacl.c
    ├── tweetnacl.h
    ├── TWEETNACL-LICENSE.txt       # [!] MANCANTE
    ├── puff.c
    └── puff.h
```

| File | Responsabilità | Non deve fare |
|---|---|---|
| `Bitchat.h` | Dichiarare `orbit_bitchat::runMenu()` | Includere NimBLE o TweetNaCl |
| `BitchatProtocol.*` | Identità NVS, packet/TLV, Ed25519, DEFLATE, cache peer, clock | Chiamare NimBLE, disegnare UI |
| `BitchatBle.*` | Init/deinit NimBLE, GATT server/client, adv/scan, MTU, callback | Conoscere il formato messaggi o la UI |
| `BitchatUi.cpp` | Menu, chat, input, cronologia, start/stop transport | Chiamare `nimble_*` o crypto |
| `tweetnacl.*` | Ed25519/X25519/SHA-256 | Logica Orbit |
| `puff.*` | Inflate DEFLATE (RFC 1951) per i payload compressi | Logica Orbit |
| `CMakeLists.txt` | Sorgenti, include, REQUIRES | Elencare file inesistenti o ometterne uno usato |
| `tests/` | Verifica host di packet/firma/padding/TLV/DEFLATE | Entrare nella build firmware |
| `README.md` | Build, integrazione, API, limiti, licenza | Contraddire codice e `CONTROL_PROTOCOL.md` |

Regole di confine:

- [x] `BitchatProtocol.cpp` non include header NimBLE né `orbit_ui`.
- [x] `BitchatUi.cpp` non include `host/ble_*.h` e non chiama `nimble_port_*`.
- [ ] `BitchatBle.cpp` non include `BitchatProtocol.h` e non chiama
      `parseIncoming`/`buildMessage`. Verificare con grep.
- [x] `tweetnacl.h` e `puff.h` sono inclusi solo da `BitchatProtocol.cpp`,
      dentro `extern "C"`.
- [ ] `CMakeLists.txt` elenca `puff.c`, oltre a `tweetnacl.c`.

---

## 3. Interfacce: nessuna funzione mancante, nessun duplicato

### 3.1 API pubblica

| Header | Funzione | Contratto |
|---|---|---|
| `Bitchat.h` | `void runMenu()` | Bloccante; menu BitChat, chat con start/stop transport |
| `BitchatProtocol.h` | `bool identityLoad/Ensure(Identity*)` | Identità in NVS; false su errore |
| | `uint64_t nowMs()` | Unix epoch ms; monotono; uptime+offset senza RTC |
| | `void syncClockFromPeer(uint64_t)` | Offset dal timestamp peer; solo announce verificato |
| | `bool clockSynced()` | true se `time()` valido o offset peer |
| | `bool buildAnnounce(...)` | ANNOUNCE TLV firmato, **senza recipient** |
| | `bool buildMessage(...)` | MESSAGE UTF-8 firmato, recipient 8×FF |
| | `bool parseIncoming(...)` | Verifica firma, decodifica, DEFLATE, cache peer |
| | `const char* peerNickname(const uint8_t[8])` | Nickname cache, o `""` |
| `BitchatTransport.h` | `bool transportStart(PacketCallback)` | Init NimBLE + GATT; callback dal task host |
| | `void transportStop()` | Stop/deinit idempotente |
| | `bool transportRunning()` | Stato owner |
| | `int transportSend(const uint8_t*, size_t)` | Peer che hanno accettato; 0 se nessuno/MTU basso |
| | `int transportPeerCount()` | Connessioni attive |
| | `bool transportHasSubscriber()` | Almeno un CCCD sottoscritto |

- [x] `transport*` sono definite in `BitchatBle.cpp`; niente undefined reference
      sul transport.
- [x] Ogni altra dichiarazione ha una definizione.
- [x] Nessun header duplicato.
- [x] Simboli C++ in `namespace orbit_bitchat`; helper in anonymous namespace.
      Eccezioni C: `randombytes`, `puff`, `crypto_*_tweet`.
- [x] `extern "C"` attorno a `tweetnacl.h` e `puff.h`; `randombytes` linkage C.
- [x] C++17, nessuna feature C++20.
- [ ] `peerNickname()` ritorna un puntatore alla cache dopo il rilascio di
      `g_peerMux` (righe ~794-810): un altro task può sovrascrivere il buffer.
      Copiare subito o cambiare API in
      `bool peerNickname(const uint8_t[8], char* out, size_t cap)`.
- [ ] `transportStart` deve essere idempotente e non deinizializzare lo stack
      di un altro componente. Il codice usa `g_hostInited` (vero solo per il
      proprio stack), quindi il caso “stack occupato da orbit_chat” sembra
      sicuro; verificare con un test di sequenza.
- [ ] `transportStop` deve essere idempotente e sicuro senza start.
- [ ] Il callback è un function pointer senza capture; contesto documentato:
      **task host NimBLE**, mai task UI.

### 3.2 Contratto di protocollo: `CONTROL_PROTOCOL.md` è la fonte

`CONTROL_PROTOCOL.md` è la specifica di controllo con fonti e commit. Il codice
è stato in gran parte allineato; restano questi punti.

- [x] **MESSAGE pubblico = UTF-8 grezzo**, non `BitchatMessage` binario, non
      TLV, non NUL. `buildMessage`/`parseIncoming` sono corretti; il formato
      binario riguarda i DM Noise, fuori scope.
- [x] **ANNOUNCE senza recipient (H5)**: `buildAnnounce` passa `nullptr` a
      `buildSignedPacket`; `buildMessage` passa `kBroadcastId`. Il test
      `protocol_host` asserisce `announceLen == 161`. Corretto.
- [x] **Padding del filo (P7)**: announce/message escono non paddati; solo la
      preimage di firma è paddata. `buildSignedPacket` non applica padding al
      frame in uscita; il test asserisce 161/174. Corretto.
- [x] **Padding preimage**: `paddedFrameSize` implementa `n+16` e il guard
      `1..255`; test P4/P5 presenti o da aggiungere.
- [x] **TTL**: wire 7, preimage 0.
- [x] **Firma**: Ed25519 sulla preimage ricostruita; `HAS_SIGNATURE` settato
      dopo; niente padding wire nella preimage.
- [x] **Peer ID**: primi 8 byte SHA-256 della Noise pub; binding verificato
      nell'ANNOUNCE.
- [x] **TLV ANNOUNCE**: `0x01 nickname`, `0x02 noise pub 32`, `0x03 signing pub
      32`; tutti obbligatori.
- [x] **MESSAGE recipient**: 8×FF; il parser accetta anche recipient assente.
- [x] **Compressione (R1)**: `parseIncoming` gestisce `IS_COMPRESSED` con
      `puff` (`[u16 original size][raw DEFLATE]`). Il test host copre un
      messaggio compresso.
- [!] **MESSAGE firmato obbligatorio (M3)**: `parseIncoming` continua a
      mostrare MESSAGE senza firma o con chiave non in cache (commento righe
      ~772-775). La specifica dice: senza firma o senza chiave nota → scarto.
      Oggi un peer può iniettare testo non autenticato.
- [ ] **Dedup (M7/M8)**: manca un seen-set bounded e il filtro timestamp
      ±10 minuti sui MESSAGE. Un relay/replay può duplicare o iniettare
      messaggi vecchi.
- [ ] **Proprio peer ID (O25)**: non viene scartato; un relay del proprio
      messaggio può riapparire in cronologia.
- [ ] **Frame >512 / fragment 0x20 (H8/R11)**: il parser accetta fino a 2048
      byte e non riassembla; la specifica dice scartare con log. Con
      `kMaxText=80` il caso è improbabile in uscita, ma un peer può inviarlo.
- [ ] **`Incoming` non distingue verificato/non verificato (R5)**: aggiungere
      `isVerified` o un enum di esito.
- [ ] **`senderNoisePub` è valorizzato solo per ANNOUNCE (R6)**: documentarlo
      o toglierlo.
- [ ] **`kMaxText=80`**: il frame MESSAGE è 174 byte, sotto il MTU iPhone
      ~185. È una scelta deliberata e risolve il limite 167/220; aggiornare
      `CONTROL_PROTOCOL.md` M5 (dice 220), README e `HARDWARE_TEST.md`.
- [ ] **`kMaxNickname`/UTF-8**: il troncamento in `buildAnnounce` può spezzare
      un codepoint; troncare su confine UTF-8 come `copyDisplayText`.

---

## 4. Build e configurazione

### 4.1 CMakeLists.txt attuale

```cmake
idf_component_register(
  SRCS "src/BitchatProtocol.cpp" "src/BitchatBle.cpp" "src/BitchatUi.cpp"
       "third_party/tweetnacl.c"
  INCLUDE_DIRS "include"
  PRIV_INCLUDE_DIRS "src" "third_party"
  REQUIRES bt mbedtls orbit_ui orbit_hal orbit_settings nvs_flash
)
```

- [!] Aggiungere `"third_party/puff.c"` agli `SRCS`: `puff()` è usato da
      `BitchatProtocol.cpp`; senza, il link fallisce. I test host lo compilano
      separatamente, quindi non lo rilevano.
- [!] Aggiungere `esp_timer` ai `REQUIRES`: `BitchatProtocol.cpp` include
      `<esp_timer.h>` e chiama `esp_timer_get_time()`. Oggi passa solo per
      transitività da `orbit_ui`.
- [x] `mbedtls` presente per SHA-256.
- [x] `nvs_flash` presente per l'identità.
- [ ] `PRIV_INCLUDE_DIRS "src"` è vuoto di header privati; `third_party` serve.
      `BitchatProtocol.cpp` usa ancora `../third_party/puff.h` e
      `../third_party/tweetnacl.h`: uniformare a `"puff.h"`/`"tweetnacl.h"`.
- [ ] `orbit_hal` serve solo se la UI usa `orbit_hal::*` direttamente; oggi
      usa `orbit_compat.h`/`display::` via `orbit_ui`. Tenerlo è accettabile.
- [ ] `orbit_settings` non è usato da `BitchatUi.cpp` (nickname in NVS
      `orbit-bitchat`). Se non serve, togliere; se si vuole unificare il
      nickname con `orbit_settings::nickname()`, farlo ora e documentare la
      fonte di verità.
- [ ] `orbit_chat` non va nei REQUIRES: nessuna chiamata incrociata.
- [x] `tweetnacl.c`/`puff.c` compilano come C; non rinominarli `.cpp`.
- [ ] I test host non entrano nella build firmware: `tests/` è escluso dal
      CMake, corretto.

### 4.2 sdkconfig: oggi vs richiesto

| Voce | `sdkconfig.defaults` | `sdkconfig` attuale | Richiesto BitChat |
|---|---|---|---|
| `CONFIG_BT_NIMBLE_ROLE_OBSERVER` | y | y | y |
| `CONFIG_BT_NIMBLE_ROLE_BROADCASTER` | y | y | y |
| `CONFIG_BT_NIMBLE_ROLE_CENTRAL` | **assente** | y | **y** |
| `CONFIG_BT_NIMBLE_ROLE_PERIPHERAL` | **assente** | y | **y** |
| `CONFIG_BT_NIMBLE_MAX_CONNECTIONS` | **1** | 3 | **3** |
| `CONFIG_BT_NIMBLE_ATT_PREFERRED_MTU` | assente | 256 | **517** (il transport chiama `ble_att_set_preferred_mtu(517)`) |
| `CONFIG_BT_NIMBLE_HOST_TASK_STACK_SIZE` | 4096 | 4096 | 4096; 6144 se il high-water è alto |
| `CONFIG_BT_NIMBLE_EXT_ADV` | n | n | n (legacy 31 B) |
| `CONFIG_BT_NIMBLE_NVS_PERSIST` | n | n | n |

- [!] Aggiornare **entrambi**: `sdkconfig.defaults` (build pulite) e
      `sdkconfig` corrente (tracciato da git). Un `sdkconfig` esistente non
      viene riscritto dal defaults.
- [ ] `MAX_CONNECTIONS=1` non basta: la app può connettersi a noi mentre noi
      siamo connessi a un altro peer; servono almeno 2-3 link.
- [ ] `ATT_PREFERRED_MTU=256` è il default; il transport lo alza a 517 a
      runtime, ma allineare il valore evita sorprese e rende il config
      leggibile. Verificare il MTU **negoziato** con iOS/Android.
- [ ] Usare `idf.py menuconfig` o modificare le coppie coerenti
      `CONFIG_BT_NIMBLE_*` / `CONFIG_NIMBLE_*` in `sdkconfig`.

### 4.3 Ciclo di vita NimBLE

Pattern già usato da `orbit_chat`/`orbit_ble` e implementato in `BitchatBle.cpp`:

1. `nimble_port_init()` (inizializza anche il controller; non chiamare
   `esp_bt_controller_enable()` a mano).
2. `ble_hs_cfg.reset_cb` / `sync_cb`.
3. `ble_svc_gap_init`, `ble_svc_gatt_init`, GATT service.
4. `ble_att_set_preferred_mtu(517)`.
5. `nimble_port_freertos_init(hostTask)`, attesa sync 2 s.
6. uscita: stop adv/scan, disconnessioni, `nimble_port_stop()`,
   `nimble_port_deinit()`; se lo stop fallisce, non forzare il deinit.

- [x] Un solo `nimble_port_init()` in `BitchatBle.cpp`.
- [x] `transportStart` controlla `g_hostInited` e non fa deinit se lo stack è
      già inizializzato.
- [ ] `BitchatUi.cpp` chiama `transportStop()` anche dopo uno start fallito
      (righe 359-365). Con il flag `g_hostInited` attuale il caso “stack di un
      altro componente” non viene deinizializzato, ma va verificato con la
      sequenza BitChat → Chat BLE → scanner.
- [ ] `transportStop` non va chiamato da un callback NimBLE.
- [ ] Dopo `transportStop()` il prossimo `runMenu()` deve rifare init/GATT da
      zero.
- [ ] GATT re-init: service registrato una volta per sessione; handle di
      connessione tracciati per notify/write.
- [ ] `ble_gatts_count_cfg`/`ble_gatts_add_svcs`/`ble_gattc_*`: log e fallimento
      pulito, senza crash.
- [ ] `transportRunning()` riflette l'owner; reset_cb → false e UI lo mostra.
- [ ] `BitchatProtocol.cpp` chiama `nvs_flash_init()` in `ensureNvs()` (righe
      ~450-458) dopo che `main.cpp` lo ha già fatto. Ridondante; se la NVS è
      piena, l'identità fallisce anche se il main è partito. Rimuoverlo o
      gestire l'errore.

### 4.4 Conflitti con orbit_chat e orbit_ble

- [!] I tre componenti possiedono lo stesso stack NimBLE: solo serializzati.
- [ ] `orbit_bitchat` non chiama `orbit_chat::shutdown()` né `orbit_ble`.
- [ ] Il hub Bluetooth è single-thread; ogni `runMenu()` è bloccante e
      deinizializza all'uscita.
- [ ] La vecchia “Chat BLE” resta nel hub, protocollo diverso; etichette
      distinte.
- [ ] `orbit_chat` forza l'indirizzo pubblico all'ingresso: verificare che
      dopo BitChat l'indirizzo non resti in uno stato inatteso per lo scanner.

---

## 5. UI e hub Bluetooth

### 5.1 Aggancio nel hub

`orbit_app/src/Home.cpp`, dentro `runBluetooth()`:

```cpp
#include "orbit_bitchat/Bitchat.h"
...
menu.addItem("BitChat", "chat", [] { orbit_bitchat::runMenu(); });
```

- [ ] `orbit_app/CMakeLists.txt`: aggiungere `orbit_bitchat` ai `REQUIRES`
      (dopo `orbit_chat`).
- [ ] `Home.cpp`: include + voce nel **hub Bluetooth**, non in Home.
- [ ] Etichetta distinta da “Chat BLE”; ordine “Scanner e BLE spam” → “BitChat”
      → “Chat BLE” (o in fondo), da decidere e documentare.
- [ ] Se il componente deve essere opzionale, usare `__has_include` come
      `orbit_ble`; altrimenti dipendenza dura come `orbit_chat`.

### 5.2 Comportamento reale di `BitchatUi.cpp`

- [x] `MenuManager menu("BitChat", "Bluetooth")`: parent corretto.
- [x] “Canale #bluetooth” → `runChat`; transport parte all'ingresso della chat
      e si ferma all'uscita (riga ~398). Il menu resta senza stack: buon
      comportamento, diverso da `orbit_ble`; documentarlo.
- [x] Start fallito → `ui::message`, nessun crash.
- [x] Nessun subscriber → `transportSend` 0 e messaggio “nessun peer”.
- [x] Cronologia ring buffer 8, snapshot sotto `portMUX`; nessuna crescita heap
      nel callback.
- [x] Input `navigation::poll()`, ENTER invia, backtick/ESC esce, backspace
      cancella.
- [!] **`kInputMax=200` vs `kMaxText=80`**: l'editor accetta 200 byte, ma
      `buildMessage` rifiuta >80 e la UI mostra “MESSAGE: build fallita”.
      Allineare `kInputMax` a 80 e dare un messaggio chiaro (“max 80 byte”).
- [!] **Clock**: `maybeAnnounce` invia ogni 5 s appena c'è un subscriber
      (righe 324-340), anche se `clockSynced()` è false. Al boot `nowMs()` è
      uptime (1970) e l'app scarta l'announce per skew. La specifica C3/C7
      dice: ascoltare, sincronizzare dal primo ANNOUNCE valido, **poi**
      trasmettere. Aggiungere il gate e riannunciare dopo il sync.
- [ ] **Compressione**: il protocol ora fa inflate e `Incoming.text` è
      limitato a 80 byte; un messaggio app >80 viene troncato. La UI deve
      mostrare un avviso (“testo troncato”) o rifiutare; il README deve dirlo.
- [ ] **Errori**: `g_lastError` è scritto da `setError` e dal callback senza
      lock (righe 54-57). Proteggere con il lock o un flag atomico.
- [ ] **`g_dirty`**: `volatile bool` scritto da callback e UI; sufficiente per
      un flag, ma se si aggiungono campi usare il lock.
- [ ] **Callback**: `onPacket` (righe 134-160) chiama `parseIncoming` nel task
      NimBLE: fa `malloc`, SHA-256, Ed25519, puff (stack <2 KB), prende
      `g_peerMux`. Il commento dice “solo stato + coda”, ma non c'è una coda.
      Con host stack 4096 è a rischio. O si copia il packet in una coda
      FreeRTOS e si parsifica nel task UI, o si misura l'high-water e si
      documenta.
- [ ] **`peerNickname`**: puntatore alla cache dopo il lock (vedi §3.1).
- [ ] **Dedup/proprio peer ID**: la UI non li filtra; vedi §3.2.
- [ ] **`Info`**: mostra solo testo statico; aggiungere peer ID, clock, MTU
      quando il transport li espone (R4/R8).

### 5.3 Testo e resa

- [x] `copyDisplayText` sanitizza i control char e tronca su UTF-8.
- [x] Editor 37×8 con scroll; cronologia 8 righe; footer `SUB`/`OFF`.
- [ ] Allineare i limiti: 80 byte out, 80 byte visualizzati, messaggio chiaro
      per il troncamento in ingresso.

---

## 6. Documentazione

### 6.1 README del componente (stale)

- [ ] File: `BitchatUi.cpp` → `src/BitchatUi.cpp`; aggiungere
      `src/BitchatBle.cpp`, `CMakeLists.txt`, `tests/`, `puff.*`.
- [!] Padding: “padding PKCS#7 a 256/512/1024/2048” descrive la **preimage di
      firma**, non il frame sul filo. I frame announce/message sono **non
      paddati** (P7); correggere il testo.
- [x] “MESSAGE broadcast in chiaro (UTF-8)” è corretto (M2).
- [!] “scan response con il peer ID”: il codice **non** mette il peer ID nello
      scan response (`rsp` = service data + UUID, 18 byte). La specifica A5 e
      `HARDWARE_TEST.md` dicono che l'advertising deve portare il peer ID.
      Decidere: aggiungere il peer ID allo scan response (serve un parametro
      in `transportStart`/`transportSetPeerId`) oppure aggiornare A5 e il
      README. Oggi README e codice si contraddicono.
- [ ] Aggiungere sezioni: Build/CMake, Integrazione orbit_app, sdkconfig/MTU,
      API, Threading, Limiti, Licenza, Test manuale.
- [ ] Limiti reali: solo canale pubblico; niente DM Noise XX, file/voice,
      Nostr, relay multi-hop, geohash; nessun reassembly `0x20`; testo max 80
      byte out/in (frame 174 B); clock senza RTC; messaggi app >80 troncati.
- [ ] Identità: namespace NVS `orbit-bitchat`, nickname default `ORBIT`,
      persistenza chiavi, cosa succede se NVS viene cancellata.
- [ ] Clock: ascolto prima del primo announce, sync dal primo ANNOUNCE
      verificato, skew max 10 minuti lato app.
- [ ] Licenza: AGPL-3.0 + TweetNaCl public domain + puff zlib-style + sorgente
      BitChat.

### 6.2 `CONTROL_PROTOCOL.md`

- [x] Fonte di verità del protocollo: fonti con commit, checklist
      H/P/F/A/M/C/O, vettori V1-V5, rischi R1-R12.
- [ ] H5/P7 sono stati corretti nel codice e nei test; aggiornare le checkbox
      e i vettori.
- [ ] M5 dice `kMaxText=220`, il codice usa 80: allineare o motivare.
- [ ] Le “Domande bloccanti” (righe 499-507) vanno chiuse: `signPriv`,
      DEFLATE (ora puff), firma MESSAGE (M3), padding wire (P7 risolto), clock
      (C3/C7), MTU/riannuncio (R4/R8).

### 6.3 `tests/HARDWARE_TEST.md`

- [!] Assume il padding wire: `rx type=01 len=256`, `tx type=02 len=256/512`.
      Il codice ora produce 161/174; aggiornare i valori attesi.
- [ ] La matematica L1 (“header 14 + sender 8 + TLV messaggio 3 + testo N +
      firma 64 = 89 + N”) non corrisponde al payload UTF-8 grezzo: il “TLV
      messaggio 3” non esiste. Correggere.
- [ ] Dice “sdkconfig già compatibile”: vero per `sdkconfig` attivo (3
      connessioni, ruoli), falso per `sdkconfig.defaults` (1, ruoli assenti).
- [ ] Cita `src/BitchatTransport.cpp`; il file reale è `src/BitchatBle.cpp`.
- [ ] Aggiungere i casi: compressione (app >80), announce senza recipient,
      frame non paddato, messaggio non firmato scartato, clock non sync.

### 6.4 `COSA-NON-FATTO.md`

Aggiungere una voce:

| Funzione | Stato 3.0 | Motivo |
|---|---|---|
| BitChat (canale pubblico `#bluetooth`) | **parziale** | solo ANNOUNCE + MESSAGE broadcast; niente DM Noise XX, file/voice, Nostr, relay multi-hop, geohash; nessun reassembly `0x20`; testo max 80 byte; clock senza RTC |

- [ ] Non togliere le voci esistenti su BLE+/BLE HID.
- [ ] Allineare la formulazione al README del componente.

### 6.5 README root

- [ ] §Funzioni, riga BLE: aggiungere “e BitChat (canale pubblico
      `#bluetooth`)”; non far sembrare che sostituisca “Chat BLE”.
- [ ] Tabella §Stato dei moduli: aggiungere `BitChat` con nota “announce +
      messaggi broadcast; niente DM/file/Nostr”.
- [ ] §Licenza: TweetNaCl, puff, BitChat.
- [ ] `CHANGELOG.md`: voce sintetica (facoltativa).

---

## 7. Checklist finale di merge

### 7.1 File e coerenza

- [ ] Tutti i file di §2 presenti; nessun `.cpp`/header orfano.
- [ ] `CMakeLists.txt` elenca `src/BitchatBle.cpp`, `third_party/tweetnacl.c`
      **e `third_party/puff.c`**.
- [ ] `CMakeLists.txt` ha `esp_timer` nei REQUIRES.
- [ ] Nessun file di build/log/`.pio`/`build/`/backup/`*.bin`; `tests/__pycache__`
      e `puff.o` rimossi.
- [ ] `README.md` e `MERGE_CHECKLIST.md` non citano file inesistenti.
- [ ] Nessun header duplicato o copia di `tweetnacl.h`/`puff.h` in `include/`.
- [ ] `grep -R "namespace orbit_bitchat"` su tutti i `.cpp/.h`.
- [ ] `grep -R "nimble_port_init"` → un solo call site in `BitchatBle.cpp`.
- [ ] `grep -R "randombytes"` → una sola definizione, linkage C.
- [ ] `grep -R "puff"` → `puff.h` incluso in `extern "C"`, `puff.c` in CMake.
- [ ] `grep -R "orbit_chat\|orbit_ble"` → nessuna chiamata incrociata.

### 7.2 Integrazione

- [ ] `orbit_app/CMakeLists.txt` contiene `orbit_bitchat`.
- [ ] `Home.cpp` include `orbit_bitchat/Bitchat.h` e ha la voce nel hub.
- [ ] `sdkconfig.defaults` e `sdkconfig` hanno ruoli central/peripheral,
      `MAX_CONNECTIONS=3`, MTU 517 (o valore misurato).
- [ ] Nessun doppio `nimble_port_init`: sequenza BitChat → Chat BLE → scanner.
- [ ] La vecchia Chat BLE e lo scanner funzionano ancora.

### 7.3 Host test (lead, senza hardware)

```powershell
cd C:\Users\utente\Desktop\opencode\cardputer\orbit-wt-mascot\firmware\components\orbit_bitchat
powershell -ExecutionPolicy Bypass -File tests\run_host_test.ps1
```

- [ ] `verify_packet.py --self-test` passa.
- [ ] `nacl_host` compila e riproduce le firme dei vettori.
- [ ] `protocol_host` selftest passa (161/174, DEFLATE).
- [!] La fase 5 (confronto con l'app ufficiale) riporta **0 findings**, non
      solo exit code 0: oggi le divergenze sono WARN e non falliscono. Con M3
      e peer ID adv ancora aperti, la fase 5 deve fallire, non avvisare.

### 7.4 Build (lead)

Da `C:\Users\utente\Desktop\opencode\cardputer\orbit-wt-mascot`:

```powershell
# build rapida (senza patch deauth)
powershell -ExecutionPolicy Bypass -File tools\idf.ps1 build

# se si cambia sdkconfig
powershell -ExecutionPolicy Bypass -File tools\idf.ps1 reconfigure
powershell -ExecutionPolicy Bypass -File tools\idf.ps1 build

# dimensioni
powershell -ExecutionPolicy Bypass -File tools\idf.ps1 size-components
powershell -ExecutionPolicy Bypass -File tools\idf.ps1 size

# build di consegna + flash COM5
powershell -ExecutionPolicy Bypass -File tools\build_offensive.ps1
powershell -ExecutionPolicy Bypass -File tools\build_offensive.ps1 -Flash -Port COM5

# monitor
powershell -ExecutionPolicy Bypass -File tools\idf.ps1 -p COM5 monitor
```

- [!] Build senza errori: nessun undefined reference a `puff`, `transport*`,
      `randombytes`, `crypto_*`, `nimble_*`, `nvs_*`, `esp_timer_*`.
- [ ] Nessun errore GATT/CCCD a runtime.
- [ ] `orbitos.bin` < `0x2B0000` (2.818.048 B); il binario attuale è ~1.645.472 B.
- [ ] `size-components`: annotare flash/RAM di `orbit_bitchat`.
- [ ] `tools\check_size.ps1` (facoltativo) passa.
- [ ] Il flash scrive solo app + otadata: NVS (identità) resta.

### 7.5 Test sul dispositivo (lead)

- [ ] Boot → Home → Bluetooth → BitChat: menu, nessun crash, heap ≥ ~32 KB.
- [ ] “Canale #bluetooth”: transport avviato, `SUB` quando l'app connette.
- [ ] Identità in NVS: stesso peer ID al riavvio.
- [ ] App ufficiale release/mainnet: scopre il dispositivo, riceve ANNOUNCE,
      mostra il nickname.
- [ ] Messaggio app → Cardputer: compare; testo corto e lungo (>80, verifica
      troncamento/inflate).
- [ ] Messaggio Cardputer → app: compare.
- [ ] Clock: il primo ANNOUNCE non parte prima del sync; nessun errore di skew.
- [ ] Uscita BitChat → Chat BLE legacy → scanner BLE: tutto funziona.
- [ ] 10 cicli apri/chiudi: heap stabile, nessun leak.
- [ ] Nessun peer: invio non crasha.
- [ ] Log: nessun `nimble_port_init rc!=0`, nessun `ble_gatts_add_svcs` errore,
      nessun watchdog.

---

## 8. Rischi di integrazione noti

| # | Rischio | Impatto | Mitigazione / verifica |
|---|---|---|---|
| 8.1 | **`puff.c` non in CMake** | Bloccante di build: undefined reference `puff`. | Aggiungere `third_party/puff.c` agli SRCS; i test host non lo rilevano perché lo compilano a parte. |
| 8.2 | **MESSAGE non firmato accettato (M3)** | Alto: testo non autenticato in chat; replay. | Scartare MESSAGE senza firma o con chiave non cached; `isVerified`. |
| 8.3 | **Peer ID non nello scan response (A5)** | Alto: se l'app fa binding su adv ID, non connette; README e codice si contraddicono. | Decidere con Micael/Jonni: aggiungere peer ID a `rsp` (serve API) o aggiornare A5. Testare con app. |
| 8.4 | **Dedup/skew/own ID** | Alto: duplicati, replay, eco dei propri messaggi. | Seen-set bounded + timestamp ±10 min + scarto `senderID == self`. |
| 8.5 | **Clock/bootstrap (C3/C7)** | Alto: al boot l'announce ha timestamp 1970/uptime; l'app lo scarta. | Gate `clockSynced()` prima del primo announce; riannunciare dopo il sync. |
| 8.6 | **`kInputMax=200` vs `kMaxText=80`** | Alto UX: si scrive 200, l'invio fallisce con errore generico. | Allineare a 80 e messaggio chiaro. |
| 8.7 | **Parsing nel task NimBLE** | Alto: malloc/SHA/Ed25519/puff nel callback; host stack 4 KB. | Coda FreeRTOS + parsing nel task UI; o misurare high-water. |
| 8.8 | **`ensureNvs` ridondante** | Medio: `nvs_flash_init` dopo il main; NVS piena → identità fallisce. | Rimuovere o gestire `ESP_ERR_NVS_NO_FREE_PAGES`. |
| 8.9 | **`peerNickname` pointer** | Medio: puntatore alla cache dopo il lock; race. | Copiare subito o API con buffer. |
| 8.10 | **`transportStop` dopo start fallito** | Medio: verificare che non deinizializzi lo stack di `orbit_chat`/`orbit_ble`. | Flag `g_hostInited` attuale sembra safe; test di sequenza. |
| 8.11 | **MTU reale** | Alto: il transport chiede 517, ma iOS/Android possono negoziare meno; `transportSend` rifiuta `len+3 > mtu`. | Loggare `ble_att_mtu`; con testo max 80 il frame 174 entra in MTU ≥177. |
| 8.12 | **Nessun reassembly `0x20`** | Medio: messaggi app >80/512 possono arrivare frammentati; scartati. | Documentare; scartare con log; con `kMaxText=80` il caso out è limitato. |
| 8.13 | **Vecchia Chat BLE** | Alto: stesso stack NimBLE; doppio init = fallimento. | Un owner per sessione; stop su ogni uscita; test sequenza. |
| 8.14 | **UUID/CCCD NimBLE** | Alto: `BLE_UUID128_INIT` little-endian; errore → service invisibile. | Verificare con nRF Connect; UUID mainnet; CCCD 0x2902. |
| 8.15 | **Test/docs disallineati** | Medio: `HARDWARE_TEST` e README assumono 256/512 e padding; la fase 5 è WARN. | Aggiornare a 161/174 e rendere le divergenze fallimenti. |
| 8.16 | **Identità/NVS** | Medio: chiavi in chiaro; NVS cancellata = nuova identità; app pinna la signing key. | Documentare; test riavvio; non rigenerare se esistono. |
| 8.17 | **Wi-Fi + BLE** | Medio: convivenza radio/heap; WiFi attivo può far fallire lo start. | Test con WiFi on/off; UI mostra errore, non crash. |
| 8.18 | **UUID testnet** | Medio: app DEBUG usa `...4B5A`; non vede la Cardputer. | Usare app release mainnet `...4B5C`; documentare. |
| 8.19 | **Licenze** | Medio: TweetNaCl senza notice; puff zlib da attribuire; brief dice GPLv3 ma è AGPL-3.0. | Aggiungere notice/attribuzioni; correggere il brief. |

---

## 9. Incoerenze rilevate oggi

### 9.1 Codice vs `CONTROL_PROTOCOL.md`

1. **M3 — firma MESSAGE**: la specifica dice firma obbligatoria; il codice
   mostra MESSAGE senza firma o con chiave non cached (righe ~772-775).
2. **M7/M8 — dedup/skew**: mancano seen-set e filtro ±10 minuti sui MESSAGE.
3. **O25 — proprio peer ID**: non viene scartato.
4. **R11 — fragment**: il parser accetta fino a 2048 byte ma non riassembla
   `0x20`; la specifica dice scartare con log.
5. **R5 — `isVerified`**: `Incoming` non distingue verificato/non verificato.
6. **R6 — `senderNoisePub`**: valorizzato solo per ANNOUNCE, non documentato.
7. **A5/adv — peer ID**: `BitchatBle.cpp` omette il peer ID dallo scan
   response (`rsp` 18 byte, solo service data+UUID), mentre A5 e
   `HARDWARE_TEST.md` lo richiedono. L'API `transportStart(PacketCallback)`
   non permette di passarlo: serve una modifica di interfaccia o un
   aggiornamento della specifica.
8. **R2 — `signPriv`**: il codice usa `signPriv+32` come pubblica e
   `crypto_sign_keypair` scrive `seed||pub`; sembra corretto, ma va provato con
   V1.
9. **R1 — compressione**: implementata con puff e testata; il CMake non la
   compila. Verificare il cap di decompressione e il troncamento a 80 byte.

### 9.2 README vs codice/specifica

10. Padding del filo descritto come sempre applicato; il codice non padda
    announce/message (P7).
11. “scan response con il peer ID” vs codice che lo omette.
12. File: cita `BitchatUi.cpp` senza `src/`, `BitchatTransport.*` invece di
    `src/BitchatBle.cpp`, non cita `CMakeLists.txt`, `tests/`, `puff.*`.
13. Clock: dice “primo pacchetto ricevuto”; la specifica dice “primo ANNOUNCE
    verificato” (C3/C4).
14. Non documenta compressione, limite 80, fragment, dedup, `isVerified`.

### 9.3 `HARDWARE_TEST.md` vs codice/specifica

15. Annonce atteso 256 byte vs 161 del codice/test.
16. Messaggi attesi 256/512 vs 174/… non paddati.
17. “sdkconfig già compatibile” vs `sdkconfig.defaults` 1 connessione e ruoli
    assenti; `sdkconfig` MTU 256 vs 517 runtime.
18. Cita `src/BitchatTransport.cpp`; il file è `src/BitchatBle.cpp`.
19. La matematica L1 include un “TLV messaggio 3” inesistente nel payload
    UTF-8 grezzo.

### 9.4 CMake/build

20. `third_party/puff.c` non è negli SRCS.
21. `esp_timer` non è nei REQUIRES espliciti.
22. `PRIV_INCLUDE_DIRS "src"` senza header privati; path relativi
    `../third_party/*.h` invece di `"*.h"`.
23. `tests/__pycache__` è un artefatto.

### 9.5 UI/threading

24. `kInputMax=200` vs `kMaxText=80`.
25. `onPacket` parsifica nel task NimBLE, mentre il commento dice “solo stato +
    coda”; non c'è coda.
26. `g_lastError` scritto senza lock e letto dal task UI.
27. `transportStop` dopo start fallito (verificare ownership).
28. `peerNickname` pointer.
29. Clock non gate: announce prima del sync.

### 9.6 Integrazione e licenza

30. `orbit_app/CMakeLists.txt` e `Home.cpp` non hanno BitChat.
31. `sdkconfig.defaults` non ha ruoli central/peripheral e ha
    `MAX_CONNECTIONS=1`.
32. README root e `COSA-NON-FATTO.md` non citano BitChat.
33. Brief “GPLv3” vs `LICENSE` AGPL-3.0.

---

## 10. Ordine di merge consigliato

### 10.1 Prima del merge: chiudere i bloccanti

1. **Build**: aggiungere `third_party/puff.c` e `esp_timer` al CMake; build
   firmware (non solo host test).
2. **M3/M7/M8/O25**: firma MESSAGE obbligatoria, dedup, skew, self-ID.
3. **A5/adv**: decidere peer ID nello scan response; se sì, estendere
   `transportStart`/`transportSetPeerId` e aggiungerlo a `rsp` (2+16+8 = 26 B,
   entra nei 31 B). Se no, aggiornare `CONTROL_PROTOCOL.md` A5 e README.
4. **UI**: `kInputMax=80`, gate clock, messaggio di troncamento, errore chiaro.
5. **Threading**: coda o misurazione high-water per `onPacket`.
6. **Docs**: README, `HARDWARE_TEST.md`, checkbox `CONTROL_PROTOCOL.md`,
   `COSA-NON-FATTO.md`, README root.

### 10.2 Ordine di review/merge tra i ruoli

1. **Micael — protocol** (`BitchatProtocol.*`, puff, test,
   `CONTROL_PROTOCOL.md`): M3/M7/M8/O25, aggiornare M5 a 80, verificare V1.
2. **Jonni — transport** (`BitchatBle.cpp`, `BitchatTransport.h`): peer ID
   adv/A5, ownership, MTU, subscribe/riannuncio, stop idempotente.
3. **Titti — UI/CMake** (`BitchatUi.cpp`, `CMakeLists.txt`, README): CMake
   puff/esp_timer, `kInputMax=80`, gate clock, threading, docs.
4. **Integrazione** (`orbit_app/CMakeLists.txt`, `Home.cpp`,
   `sdkconfig.defaults`, `sdkconfig`): dopo che il componente compila da solo.
5. **Documentazione** (README root, `COSA-NON-FATTO.md`, CHANGELOG,
   `HARDWARE_TEST.md`): ultimo.
6. **Flash/test** (lead): dopo build pulita e host test 0 findings.

### 10.3 Ordine di commit consigliato

1. `fix(bitchat): build completa con puff ed esp_timer` — CMake.
2. `feat(bitchat): M3/dedup/self-ID` — protocol + test.
3. `feat(bitchat): peer ID in adv/scan response` — transport/API + test.
4. `fix(bitchat): UI 80 byte e gate clock` — UI.
5. `feat(app): aggancio BitChat nel hub Bluetooth` — orbit_app.
6. `chore(bt): ruoli/MTU/connections per BitChat` — sdkconfig.
7. `docs(bitchat): README, limiti e attribuzioni` — docs.

Se i file arrivano insieme, i commit 1-4 possono essere un **unico commit
atomico** del componente; l'ordine di review resta §10.2. Non mergiare con
`puff.c` fuori dal CMake: il firmware non linka.

### 10.4 Gate di merge

- [ ] `tests/run_host_test.ps1` verde, **0 findings** fase 5.
- [ ] `idf.py build` verde con componente e aggancio `orbit_app`.
- [ ] Nessun undefined reference e nessun doppio init NimBLE.
- [ ] Test app ufficiale release/mainnet su hardware, incluso testo >80 e
      clock.
- [ ] Vecchia Chat BLE e scanner BLE funzionanti.
- [ ] README/COSA/HARDWARE_TEST allineati.
- [ ] Licenze e attribuzioni presenti.
- [ ] Lead ha approvato flash COM5 e test RF.

---

*Fine checklist. Questo file è l'unica modifica prodotta da Culli: nessun
sorgente, CMake, sdkconfig o README è stato toccato.*
