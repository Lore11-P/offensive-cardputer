> **Stato: design storico.** Implementazione e stato reale: `README.md` e `src/`. Dove qui si citano 220 byte o frame padded 256/512, vale il README: testo max **80 B**, ANNOUNCE **161 B**, MESSAGE **174 B**, non padded.

# CONTROL_BLE — trasporto NimBLE per BitChat

Documento di controllo per la review di `src/BitchatBle.cpp`.
Perimetro: solo trasporto (adv/scan/GATT/MTU/lifecycle). Nessuna logica di
protocollo, nessuna modifica al firmware.

Fonti usate (lette il 2026-12-06):

| Sigla | Fonte |
|---|---|
| `AND-SRV` | bitchat-android `mesh/BluetoothGattServerManager.kt` (main) |
| `AND-CLI` | bitchat-android `mesh/BluetoothGattClientManager.kt` (main) |
| `AND-BC` | bitchat-android `mesh/BluetoothPacketBroadcaster.kt` (main) |
| `AND-CONST` | bitchat-android `util/AppConstants.kt` (main) |
| `AND-PAD` | bitchat-android `mesh/BLEPacketPaddingPolicy.kt` (main) |
| `AND-PM` | bitchat-android `mesh/PowerManager.kt` (main) |
| `ESP32C` | hackerhouse-opensource/bitchat-esp32 `src/main.c` (main, Zephyr: riferimento di comportamento, **non** di API) |
| `IOS` | permissionlesstech/bitchat `bitchat/Services/BLE/*.swift` (main) |
| `CFG` | `C:\Users\utente\esp\esp-idf-v5.4\components\bt\host\nimble\Kconfig.in` |
| `NIMBLE` | `C:\Users\utente\esp\esp-idf-v5.4\components\bt\host\nimble\nimble\nimble\host\include\host` |
| `SRC` | `C:\Users\utente\esp\esp-idf-v5.4\components\bt\host\nimble\nimble\nimble\host\src` |
| `EX` | `C:\Users\utente\esp\esp-idf-v5.4\examples\bluetooth\nimble` |

---

## 0. TL;DR — le sei cose che rompono tutto

1. **MTU default 256.** `CONFIG_BT_NIMBLE_ATT_PREFERRED_MTU` vale `256` di
   default (`CFG`, `BT_NIMBLE_ATT_PREFERRED_MTU`). Senza
   `ble_att_set_preferred_mtu(517)` i frame da 256 byte non passano (256 > 253)
   e quelli da 512 nemmeno. Va chiamata **prima** dello sync.
2. **NimBLE tronca in silenzio.** Ogni PDU ATT più lunga di `MTU-3` viene
   tagliata da `ble_att_tx()` → `ble_att_truncate_to_mtu()` (`SRC/ble_att_cmd.c:57-81`,
   `SRC/ble_att.c:401-413`), con ritorno 0. Un notify/write troppo grande
   arriva corrotto, non fallisce.
3. **`CONNECT` e `LINK_ESTAB` sono entrambi emessi** (`SRC/ble_gap.c:1060-1066`,
   `1083-1095`, `2468/2506`). Se li gestisci entrambi conti la connessione due
   volte; l'esempio `bleprph` gestisce solo `LINK_ESTAB` (`EX/bleprph/main/main.c:238`).
4. **Il notify non controlla la sottoscrizione.** `ble_gatts_notify_custom()`
   non guarda il CCCD (`SRC/ble_gattc.c:4410-4474`). L'ANNOUNCE inviato appena
   connesso, prima che il telefono scriva il CCCD, viene perso. Serve
   `BLE_GAP_EVENT_SUBSCRIBE` (o `ble_gatts_chr_updated()`, che invece filtra,
   `SRC/ble_gatts.c:2048-2104`).
5. **`transportStart()` non riceve il peer ID** (`BitchatTransport.h:15`):
   il service data con il peer ID nel scan response previsto dal README non è
   implementabile senza aggiungere un parametro/setter. Vedi §9.
6. **Gli UUID 128-bit in NimBLE sono al contrario** rispetto alla stringa
   canonica: `BLE_UUID128_INIT` prende i byte LSByte-first
   (`EX/bleprph/main/gatt_svr.c:33-48`). Un UUID scritto “come sul sito”
   produce un service che nessuna app vede.

---

## 1. UUID 128-bit

### 1.1 Byte order

`ble_uuid128_t.value[16]` è little-endian (LSB first); la stringa canonica
`XXXXXXXX-XXXX-XXXX-XXXX-XXXXXXXXXXXX` è big-endian. La regola è: **invertire
tutti i 16 byte**. Riferimento: `EX/bleprph/main/gatt_svr.c:33-35` dichiara
`BLE_UUID128_INIT(0x2d,0x71,...)` per il UUID canonico
`59462f12-9543-9999-12c8-58b459a2712d` del sample.

Valori esatti per BitChat:

```c
// F47B5E2D-4A9E-4C5A-9B3F-8E1D2C3A4B5C
static const ble_uuid128_t s_svc_uuid = BLE_UUID128_INIT(
    0x5c, 0x4b, 0x3a, 0x2c, 0x1d, 0x8e, 0x3f, 0x9b,
    0x5a, 0x4c, 0x9e, 0x4a, 0x2d, 0x5e, 0x7b, 0xf4);

// A1B2C3D4-E5F6-4A5B-8C9D-0E1F2A3B4C5D
static const ble_uuid128_t s_chr_uuid = BLE_UUID128_INIT(
    0x5d, 0x4c, 0x3b, 0x2a, 0x1f, 0x0e, 0x9d, 0x8c,
    0x5b, 0x4a, 0xf6, 0xe5, 0xd4, 0xc3, 0xb2, 0xa1);
```

In alternativa `ble_uuid_from_str(&any, "F47B...4B5C")` (`NIMBLE/ble_uuid.h:264`)
su una `ble_uuid_any_t` **statica**, chiamata prima di `ble_gatts_add_svcs`.
Non usare una variabile locale: il GATT DB tiene il puntatore.

### 1.2 Service, characteristic, CCCD

| Elemento | UUID | Dove |
|---|---|---|
| Service primario | `F47B5E2D-4A9E-4C5A-9B3F-8E1D2C3A4B5C` | `AND-CONST:26-30`, `AND-SRV:347` |
| Characteristic | `A1B2C3D4-E5F6-4A5B-8C9D-0E1F2A3B4C5D` | `AND-CONST:28`, `AND-SRV:331-339` |
| CCCD | `0x2902` (`00002902-...`) | `AND-CONST:29`; **auto-generato** da NimBLE |

Proprietà richieste, allineate al server Android
(`AND-SRV:331-339`):

```c
.flags = BLE_GATT_CHR_F_READ |
         BLE_GATT_CHR_F_WRITE |
         BLE_GATT_CHR_F_WRITE_NO_RSP |
         BLE_GATT_CHR_F_NOTIFY,
```

- `WRITE_NO_RSP` è obbligatorio: il client Android scrive con
  `WRITE_TYPE_NO_RESPONSE` (`AND-BC:557-565`).
- `WRITE` serve al path con risposta (e a iOS, che può scegliere con response).
- `NOTIFY` è il canale di ricezione dell'app.
- Niente `INDICATE`, niente `WRITE_ENC/AUTHEN`: BitChat non fa pairing; quei
  flag farebbero fallire la write con `Insufficient Authentication`.
- **Non aggiungere un descrittore 0x2902**: NimBLE lo aggiunge da solo quando
  c'è `BLE_GATT_CHR_F_NOTIFY` (`NIMBLE/ble_gatt.h:951-955`). Aggiungerlo a mano
  crea un secondo CCCD e confonde i client.

### 1.3 Trappole

- UUID invertito ⇒ l'app non trova il service e disconnette
  (`AND-CLI:522-563`).
- `BLE_UUID128_INIT` con 16 byte “canonici” compila, ma il device è invisibile
  a livello GATT. Verificare con nRF Connect che il service mostrato sia
  `F47B5E2D-...`, non un UUID trasposto.
- Il CCCD deve essere leggibile/scrivibile: lo gestisce lo stack; non
  dichiarare permessi custom.

---

## 2. Advertising

### 2.1 Primary packet: solo flags + service UUID

L'app Android filtra i risultati con `scanRecord.serviceUuids` e scarta tutto
ciò che non contiene il service (`AND-CLI:382-386`). Quindi il UUID deve stare
nel **primary advertising**, non solo nel scan response.

```c
struct ble_hs_adv_fields f = {0};
f.flags = BLE_HS_ADV_F_DISC_GEN | BLE_HS_ADV_F_BREDR_UNSUP; // 0x06
f.uuids128 = &s_svc_uuid;
f.num_uuids128 = 1;
f.uuids128_is_complete = 1;
rc = ble_gap_adv_set_fields(&f);   // NIMBLE/ble_gap.h:1548
```

Byte on-air attesi (21 byte):

```
02 01 06  11 07  5c 4b 3a 2c 1d 8e 3f 9b 5a 4c 9e 4a 2d 5e 7b f4
```

`BLE_HS_ADV_MAX_SZ` = 31 (`NIMBLE/ble_hs_adv.h:30-33`). 18 (UUID128) + 3
(flags) = 21: restano 10 byte. **Non mettere nome device né TX power**: con il
nome si supera 31 e `ble_gap_adv_set_fields()` torna `BLE_HS_EMSGSIZE`
(`SRC/ble_hs_adv.c:52-54`), lasciando il device muto. L'esempio `bleprph`
mette nome e TX power perché usa un UUID a 16 bit; noi no.

### 2.2 Scan response: service data con il peer ID

Il server Android mette gli **8 byte** del peer ID come service data nel scan
response (`AND-SRV:396-408`), e il client li rilegge solo se
`serviceData.size >= 8` (`AND-CLI:392-398`). È così che Android deduplica
anche quando il MAC ruota (commento `AND-SRV:396-397`).

In NimBLE `svc_data_uuid128` è il payload **grezzo** dell'AD 0x21: prima i 16
byte del UUID (little-endian), poi i dati (`SRC/ble_hs_adv.c:845-851`).

```c
static uint8_t s_scan_rsp[16 + 8];
memcpy(s_scan_rsp, s_svc_uuid.value, 16);
memcpy(s_scan_rsp + 16, peer_id, 8);       // peer_id = Identity.peerId

struct ble_hs_adv_fields r = {0};
r.svc_data_uuid128 = s_scan_rsp;
r.svc_data_uuid128_len = sizeof(s_scan_rsp); // 24
rc = ble_gap_adv_rsp_set_fields(&r);         // NIMBLE/ble_gap.h:1562
```

Byte on-air attesi (26 byte):

```
19 21  5c 4b 3a 2c 1d 8e 3f 9b 5a 4c 9e 4a 2d 5e 7b f4  <peer 8 byte>
```

26 ≤ 31: ci sta. Con peer ID a 16 byte sarebbe 34 e fallirebbe — l'app
ufficiale ne usa 8, non allungarlo.

**Ordine obbligatorio:** `adv_set_fields` → `adv_rsp_set_fields` →
`ble_gap_adv_start`. Impostare i campi a caldo non aggiorna un adv già attivo.

### 2.3 Parametri GAP

```c
struct ble_gap_adv_params p = {0};
p.conn_mode = BLE_GAP_CONN_MODE_UND;   // connettibile
p.disc_mode = BLE_GAP_DISC_MODE_GEN;   // general discoverable
p.itvl_min = BLE_GAP_ADV_ITVL_MS(100); // 160 unità
p.itvl_max = BLE_GAP_ADV_ITVL_MS(250); // 400 unità
rc = ble_gap_adv_start(own_addr_type, NULL, BLE_HS_FOREVER,
                       &p, gap_event_cb, NULL);
```

Riferimento: `EX/bleprph/main/main.c:191-195`. `BLE_GAP_ADV_ITVL_MS` è in
`NIMBLE/ble_gap.h:47`; le unità sono 0,625 ms.

Intervalli consigliati:

| Modalità | Intervallo | Note |
|---|---|---|
| Fast (primi 30 s) | 30–60 ms | solo per discovery rapida |
| Default | 100–250 ms | Android Balanced = 250 ms, LowLatency = 100 ms (`AND-PM:210-225`) |
| Risparmio | 500–1000 ms | discovery lenta |

Non lasciare `itvl_min/max = 0` sperando nei default: il default dello stack
cambia per revisione e non è documentato qui.

### 2.4 Trappole

- **Adv troppo grande**: 31 byte. Qualsiasi campo in più (nome, TX power,
  UUID16 aggiuntivo) fa fallire `adv_set_fields` con `BLE_HS_EMSGSIZE`; il
  codice deve loggare e **non** chiamare `adv_start`, altrimenti il device
  resta invisibile senza errori visibili.
- **Scan response e duplicate filter**: se lo scanner NimBLE usa
  `filter_duplicates = 1`, il controller può sopprimere il scan response e il
  peer ID non arriva mai. Vedi §3.3.
- **iOS in background**: CoreBluetooth smette di pubblicare il service UUID
  quando l'app è in background (e non espone service data in adv). Testare in
  foreground. Inoltre iOS non mette mai il peer ID nel proprio adv
  (`IOS/BLERadioController.swift:90-93`): non pretendere service data da iOS.
- **Build DEBUG iOS**: `IOS/BLEService.swift:11-15` usa
  `...4B5A` (testnet) in DEBUG e `...4B5C` (mainnet) in Release. Se Jonni
  prova con una build Xcode debug, il device non comparirà mai. È la prima
  causa da escludere per “iOS non vede il service”.

---

## 3. Connessioni

### 3.1 Limite e ruoli

- `CONFIG_BT_NIMBLE_MAX_CONNECTIONS` default **3** (Kconfig.in; range 1–9 su
  S3). Cardputer: tenere 3, centrali e periferiche condividono lo stesso pool.
- Il transport deve contare solo i link “ready” (MTU/discovery fatti), non i
  pending.
- A 3 connessioni: smettere di avviare connect e, se si vuole restare
  visibili, continuare ad advertising accettando che il controller rifiuti il
  quarto; in alternativa fermare l'adv e riavviarlo su disconnect. Scegliere
  una policy e documentarla (iOS non gradisce tentativi di connessione
  rifiutati ripetuti).

### 3.2 Scan continuo

```c
uint8_t own_addr_type;
ble_hs_id_infer_auto(0, &own_addr_type); // NIMBLE/ble_hs_id.h:122

struct ble_gap_disc_params d = {0};
d.itvl = BLE_GAP_SCAN_ITVL_MS(50);   // 80 unità
d.window = BLE_GAP_SCAN_WIN_MS(25);  // 40 unità (duty cycle 50%)
d.passive = 0;                       // ATTIVO: serve per il scan response
d.filter_duplicates = 0;             // vedi 3.3
ble_gap_disc(own_addr_type, BLE_HS_FOREVER, &d, gap_event_cb, NULL);
```

`ble_gap_disc` è `NIMBLE/ble_gap.h:2240`; i parametri `NIMBLE/ble_gap.h:332-350`.
`passive = 0` è obbligatorio per ricevere il service data del §2.2.

### 3.3 Duplicate filter e scan response

`filter_duplicates = 1` (`EX/blecent/main/main.c:447`) fa scartare al
controller le ADV ripetute **per address**. Il scan response è un evento
separato (`BLE_HCI_ADV_RPT_EVTYPE_SCAN_RSP`): con il filtro attivo può essere
soppresso, e il peer ID non viene mai letto. Il firmware Zephyr usa
esplicitamente `BT_LE_SCAN_OPT_NONE` con commento “No duplicate filtering for
faster discovery” (`ESP32C:2785-2790`). Usare `0` e deduplicare in software.

Il risultato di scan va parsato con `ble_hs_adv_parse_fields()`
(`NIMBLE/ble_hs_adv.h:207`). Attenzione:

- `ADV_IND` porta il UUID (connettibilità);
- `SCAN_RSP` porta il service data;
- controllare la connettibilità solo su `ADV_IND`;
- salvare il peer ID **per address** appena arriva il scan response, perché
  l'evento successivo può essere un altro device.

### 3.4 Deduplica e race

- Tabella link: `{conn_handle, role, addr.type+addr.val, peer_id[8],
  peer_id_valid, mtu, remote_val_handle, subscribed, ready}`.
- Deduplica tentativi per address (incluso `addr.type`!), rate-limit 5 s
  (`ESP32C:2744-2752`), un solo connect in volo (`want_to_connect`,
  `ESP32C:2761-2771`).
- Deduplica per peer ID quando disponibile (Android lo fornisce); iOS no,
  quindi fallback su address. **Non usare l'address come identità
  persistente**: iOS usa RPA che ruota.
- Evitare doppia connessione incrociata: due device che si scansionano a
  vicenda possono connettersi entrambi. Il firmware Zephyr risolve con
  confronto degli address: chi ha address maggiore aspetta
  (`ESP32C:2719-2741`). Replicare la regola o accettare il doppio link e
  chiuderne uno in modo deterministico dopo l'ANNOUNCE.
- Copiare sempre `ble_addr_t` completo (`.type` + `.val`): un RPA con type
  forzato a `PUBLIC` non si connette.

### 3.5 Connect e discovery (ruolo centrale)

Sequenza corretta (modello Android: `AND-CLI:466-563`):

1. `BLE_GAP_EVENT_LINK_ESTAB` (status 0) → handle.
2. `ble_gattc_exchange_mtu(conn, cb, NULL)` (`NIMBLE/ble_gatt.h:516`).
   Android aspetta 200 ms dal connect e poi chiede 517
   (`AND-CLI:468-473`); fa discovery **solo** dopo l'MTU
   (`AND-CLI:498-520`). Se l'MTU fallisce, Android disconnette
   (`AND-CLI:515-519`): la nostra periferica deve rispondere correttamente.
3. `ble_gattc_disc_svc_by_uuid()` (`:545`) o `disc_all_svcs()` (`:529`).
4. `ble_gattc_disc_chrs_by_uuid()` (`:584`) con il range del service.
5. `ble_gattc_disc_all_dscs()` (`:626`) → trovare 0x2902 e salvare
   `dsc.handle`.
6. `ble_gattc_write_flat(conn, cccd_handle, {0x01,0x00}, 2, cb, NULL)`
   (`:790`) — **con risposta**, per sapere se la sottoscrizione è riuscita.
7. Solo ora il link è “ready”.

Non usare `ble_gattc_write_no_rsp_flat` per il CCCD: non c'è conferma e il
primo notify può andare perso.

### 3.6 Trappole

- **`CONNECT` + `LINK_ESTAB` doppi**: `ble_gap.c` emette prima `CONNECT`
  (status/handle) e subito dopo `LINK_ESTAB` con gli stessi dati. Contare solo
  `LINK_ESTAB`, oppure deduplicare per handle. L'esempio `bleprph` usa solo
  `LINK_ESTAB` (`main.c:238`).
- **Connect durante scan**: `ble_gap_connect()` torna `BLE_HS_EBUSY` se lo
  scan è attivo, a meno di `CONFIG_BT_NIMBLE_HOST_ALLOW_CONNECT_WITH_SCAN`
  (`SRC/ble_gap.c:6243/6423`; opzione S3-only, default n). O si abilita, o si
  fa `ble_gap_disc_cancel()` → connect → restart scan su LINK_ESTAB e su
  connect failure. Il firmware Zephyr tiene lo scan attivo
  (`ESP32C:2936-2974`) ma su Zephyr, non su NimBLE.
- **Adv si ferma da sola alla connessione**: dopo `LINK_ESTAB` va rifatta
  `ble_gap_adv_start` per restare scopribili (fino a 3 link). Se torna
  `BLE_HS_EALREADY`, attendere e ritentare; non loopare.
- **`BLE_HS_EALREADY` su scan/adv doppio**: tracciare `s_scanning` /
  `s_adv_active`; non chiamare due volte.
- **Discovery fallita**: se service/char/CCCD mancano, disconnettere subito
  (`AND-CLI:547-557`) invece di lasciare un link mezzo pronto che conta nel
  limite.

---

## 4. Server GATT

### 4.1 Definizione

```c
static uint16_t s_chr_val_handle;   // riempito alla registrazione

static const struct ble_gatt_chr_def s_chrs[] = {
    {
        .uuid = &s_chr_uuid.u,
        .access_cb = gatt_access,
        .arg = NULL,
        .descriptors = NULL,       // CCCD automatico
        .flags = BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_WRITE |
                 BLE_GATT_CHR_F_WRITE_NO_RSP | BLE_GATT_CHR_F_NOTIFY,
        .min_key_size = 0,
        .val_handle = &s_chr_val_handle,
    },
    { 0 }
};

static const struct ble_gatt_svc_def s_svcs[] = {
    {
        .type = BLE_GATT_SVC_TYPE_PRIMARY,
        .uuid = &s_svc_uuid.u,
        .includes = NULL,
        .characteristics = s_chrs,
    },
    { 0 }
};
```

Campi: `NIMBLE/ble_gatt.h:935-972` (chr), `975-1002` (svc), `1005-1023` (dsc),
`val_handle` riempito dallo stack (`:964-968`).

Registrazione, una sola volta prima dello sync:

```c
ble_gatts_count_cfg(s_svcs);   // :1268
ble_gatts_add_svcs(s_svcs);    // :1212
```

`ble_gatts_start()` viene chiamata dallo stack durante lo sync
(`SRC/ble_hs.c:676`), non dall'app. Ordine dell'esempio:
`EX/bleprph/main/main.c:518-562` (init → cfg → gatt_svr_init → host task).

### 4.2 Access callback: write e write-no-rsp

NimBLE chiama lo stesso `access_cb` (`NIMBLE/ble_gatt.h:928`) sia per Write
Request sia per Write Command. **Non c'è modo di distinguerli** dal contesto:
`ctxt->op` è solo `BLE_GATT_ACCESS_OP_WRITE_CHR` (`:1064-1084`). La risposta
ATT la genera lo stack in base al valore di ritorno; per il Write Command non
viene inviata.

```c
static int gatt_access(uint16_t conn, uint16_t attr,
                       struct ble_gatt_access_ctxt *ctxt, void *arg) {
    if (ctxt->op == BLE_GATT_ACCESS_OP_READ_CHR) {
        return 0;                       // valore vuoto: l'app non legge
    }
    if (ctxt->op != BLE_GATT_ACCESS_OP_WRITE_CHR) {
        return BLE_ATT_ERR_UNLIKELY;    // NIMBLE/ble_att.h:102
    }

    uint16_t len = OS_MBUF_PKTLEN(ctxt->om);
    if (len < 14 + 8 || len > sizeof(s_write_buf)) {
        return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN; // 0x0d
    }
    // 2 KB statici: NON metterli sullo stack del task host (4096).
    // La callback e' serializzata nel task host, quindi il buffer e' sicuro;
    // copiare subito nella coda del protocollo prima di ritornare.
    os_mbuf_copydata(ctxt->om, 0, len, s_write_buf);
    // accodare e ritornare; NON firmare/parsare qui dentro
    return 0;
}
```

con `static uint8_t s_write_buf[kMaxPacket];` a file scope.

Regole:

- `ctxt->om` è valido solo durante la callback; se lo si vuole trattenere
  bisogna azzerare il puntatore (`ble_gatt.h:1076-1083`), ma è più semplice
  copiare.
- Non fare parsing Ed25519/Noise dentro la callback: gira nel task host
  (`CONFIG_BT_NIMBLE_HOST_TASK_STACK_SIZE` default 4096) e blocca tutto il
  BLE. Copiare e accodare.
- Il valore di ritorno per un Write Command è ignorato; per una Write Request
  un errore ATT fa fallire la scrittura all'app. Non ritornare errori
  “generici” se il pacchetto è solo da scartare: meglio 0 e drop.
- `BLE_GATT_ACCESS_OP_WRITE_DSC` non deve arrivare per il CCCD: lo gestisce
  lo stack.

### 4.3 CCCD e sottoscrizioni

- Il CCCD è auto-generato da `BLE_GATT_CHR_F_NOTIFY`; valore 0x0001
  (`ENABLE_NOTIFICATION_VALUE`, `AND-SRV:271-296`).
- Evento: `BLE_GAP_EVENT_SUBSCRIBE` con `cur_notify` / `prev_notify`
  (`NIMBLE/ble_gap.h:811-846`). È l'unico modo pubblico per sapere se il peer
  è sottoscritto: non esiste una query “is subscribed”.
- L'evento viene emesso **solo sulla write del CCCD** (`SRC/ble_gatts.c:834`);
  su disconnect non arriva. Azzerare `subscribed` a mano su `DISCONNECT`.
- `ble_gatts_notify_custom()` **non** controlla il CCCD
  (`SRC/ble_gattc.c:4410-4474`): se chiami notify su un peer non sottoscritto
  il pacchetto parte e il telefono lo ignora. Filtrare con lo stato tracciato.
- Alternativa: `ble_gatts_chr_updated(val_handle)` (`NIMBLE/ble_gatt.h:1276`,
  impl. `SRC/ble_gatts.c:2048`) notifica **solo** i sottoscritti, ma legge il
  valore dalla read callback e non dà un conteggio per peer. Utile se si vuole
  evitare la tabella `subscribed`; non risolve il controllo MTU.

### 4.4 Notify in uscita

```c
for each ready link:
    if (len > ble_att_mtu(conn) - 3) continue;   // NIMBLE/ble_att.h:318
    struct os_mbuf *om = ble_hs_mbuf_from_flat(data, len); // ble_hs_mbuf.h:57
    if (!om) { rc = BLE_HS_ENOMEM; continue; }
    rc = ble_gatts_notify_custom(conn, s_chr_val_handle, om);
    // om è consumato anche in caso di errore (ble_gatt.h:840-841)
```

- `att_handle` è **`s_chr_val_handle`** (value handle), non il def handle.
- Ritorno 0 = accodato a L2CAP, non consegnato. La conferma vera è
  `BLE_GAP_EVENT_NOTIFY_TX` (`ble_gap.h:785-808`).
- Un mbuf nuovo per ogni peer: la funzione lo consuma.

### 4.5 Trappole

- Callback che chiama `transportSend()`/notify: consentito (il lock host è
  ricorsivo, `SRC/ble_hs.c:164-166`), ma allunga il task host e può creare
  loop di echo. Se il protocollo rilancia i pacchetti, accodare.
- Callback che blocca su una queue piena: il task host si ferma, lo stack non
  risponde più a MTU/CCCD e il telefono disconnette per supervision timeout.
- `BLE_ATT_ERR_UNLIKELY` su una write valida fa fallire l'app; usarlo solo per
  errori reali.
- Non chiamare `ble_gatts_add_svcs` a caldo: il DB GATT si costruisce allo
  sync; aggiunte dopo richiedono `Service Changed` e i telefoni cacheano.

---

## 5. Invio

### 5.1 Due path, un solo payload

| Ruolo del link | API | Conferma |
|---|---|---|
| Noi periferica (telefono connesso a noi) | `ble_gatts_notify_custom(conn, val_handle, om)` | `BLE_GAP_EVENT_NOTIFY_TX` |
| Noi centrale (noi connessi al telefono) | `ble_gattc_write_no_rsp_flat(conn, remote_val_handle, data, len)` | nessuna (Write Command) |

`ble_gattc_write_no_rsp_flat` è `NIMBLE/ble_gatt.h:736`; `ble_gattc_write_flat`
(`:790`) serve solo per il CCCD e per operazioni con risposta.
L'app Android usa esattamente `WRITE_TYPE_NO_RESPONSE` in uscita
(`AND-BC:557-565`) e notify in entrata (`AND-BC:573-581`): rispecchiarla.

### 5.2 MTU-3 e dimensioni

- Payload massimo ATT = `MTU - 3` (opcode + handle).
- MTU 23 (default, nessuno scambio) → 20 byte: non si invia nulla di utile.
- MTU 256 (default IDF) → 253 byte.
- MTU 517 (Android) → 514 byte: 512 ci sta, 256 ci sta.
- MTU 185 (tipico iOS) → 182 byte: 256 **non** ci sta, 512 nemmeno.
- `BLE_ATT_MTU_MAX` = 527 (`NIMBLE/ble_att.h:271`): 517 è valido.

Pacchetti BitChat:

- I frame pubblici (ANNOUNCE/MESSAGE) **non sono paddati** nel main corrente:
  `AND-PAD:8-16` e `IOS/BLEOutboundPacketPolicy.swift:14-37` paddano solo
  `NOISE_ENCRYPTED`/`NOISE_HANDSHAKE`. Il README del componente dice il
  contrario (“padding PKCS#7 a 256/512...”): se `BitchatProtocol.cpp` padda
  anche ANNOUNCE/MESSAGE, un annuncio diventa 256 byte e non passa né su MTU
  256 (253) né su iOS (182). **Verificare questo punto nel codice di Jonni:
  è un rischio di compatibilità iOS, non solo di trasporto.**
- I frame Noise sono paddati a 256/512: richiedono MTU ≥ 259/515.
- Con MTU basso **non troncare**: `ble_att_tx()` taglia da solo e il peer
  riceve un pacchetto corrotto con ritorno 0. Il transport deve rifiutare
  (`len > mtu-3` → skip/errore) e il layer protocollo deve frammentare
  (FRAGMENT, `AND-CONST:38-40`: soglia 512, max fragment 469) o ridurre il
  testo. Il transport attuale non ha questa API: vedi §9.

### 5.3 Cosa fare se l'MTU è basso

1. Alla connessione, come centrale, chiedere subito 517
   (`ble_gattc_exchange_mtu`). Come periferica, rispondere con il preferred
   impostato a 517 (lo fa lo stack, `SRC/ble_att_svr.c:777-825`).
2. Registrare `mtu = ble_att_mtu(conn)` per link; aggiornarlo su
   `BLE_GAP_EVENT_MTU` (`ble_gap.h:849-866`).
3. In `transportSend`, per ogni link: se `len > mtu-3`, **non inviare** e
   conteggiare il fallimento. Non tentare il long write: l'app ufficiale
   scrive senza risposta, quindi non c'è prepare/execute.
4. Se il layer protocollo non può frammentare, limitare il testo a
   `mtu-3-overhead` (overhead MESSAGE: 14 header + 8 sender + 64 firma +
   TLV; a MTU 185 restano ~90 byte di testo). Per iOS è l'unica strada finché
   non c'è FRAGMENT.

### 5.4 Trappole

- **Notifica prima del CCCD**: persa. Non inviare l'ANNOUNCE iniziale su
  “connected”; inviarlo su `BLE_GAP_EVENT_SUBSCRIBE` (`cur_notify`) o
  ripeterlo periodicamente.
- **`transportSend` “accepted” ≠ consegnato**: notify e write-no-rsp non
  hanno ACK. Il conteggio deve significare “accodato”, non “ricevuto”.
- **ENOMEM**: con 512 byte su S3 il pool msys (12 blocchi × 256 di default,
  `CFG` `BT_NIMBLE_MSYS_1_BLOCK_COUNT/SIZE`) si esaurisce con 3 peer in burst.
  Controllare il ritorno, non ignorarlo; eventualmente alzare il pool o
  inviare ai peer in sequenza.
- **Doppio invio sullo stesso peer** (due link incrociati): deduplicare per
  peer ID a livello protocollo, altrimenti l'app riceve due volte lo stesso
  pacchetto; il transport non può saperlo.

---

## 6. Ciclo di vita

### 6.1 Init (una volta)

```c
nvs_flash_init();                       // se non già fatto dall'app
nimble_port_init();                     // ESP_OK; seconda chiamata = errore
ble_hs_cfg.sync_cb = on_sync;
ble_hs_cfg.reset_cb = on_reset;
ble_hs_cfg.store_status_cb = ble_store_util_status_rr;
ble_att_set_preferred_mtu(517);         // PRIMA dello sync (ble_att.h:344)
gatt_svr_init();                        // count_cfg + add_svcs
ble_store_config_init();                // store NVS (bleprph main.c:560)
nimble_port_freertos_init(host_task);   // crea il task host
```

Riferimento: `EX/bleprph/main/main.c:518-562`.

`on_sync`:

```c
ble_hs_util_ensure_addr(0);             // EX/bleprph/main/main.c:470
ble_hs_id_infer_auto(0, &own_addr_type); // ble_hs_id.h:122
start_advertising();                    // solo ora: prima dello sync fallisce
start_scanning();
```

- `ble_gatts_start()` è automatica allo sync (`SRC/ble_hs.c:676`).
- `transportStart()` deve essere idempotente: flag statico `s_running`, e se
  già running ritorna true senza toccare NimBLE.
- Non chiamare `nimble_port_init()` due volte: la seconda torna
  `ESP_ERR_INVALID_STATE` e può lasciare i callback in stato inconsistente.

### 6.2 Stop

Ordine:

```c
s_stopping = true;                 // i callback non devono riavviare adv/scan
ble_gap_adv_stop();                // ble_gap.h:1505
ble_gap_disc_cancel();             // ble_gap.h:2311
for each link: ble_gap_terminate(h, BLE_ERR_REM_USER_CONN_TERM); // :2490
nimble_port_stop();                // blocca finché l'host non è fermo
nimble_port_deinit();              // deinit host + controller
```

- `nimble_port_stop()` **non** va chiamata dal task host: attende un semaforo
  rilasciato dal task host stesso (`SRC/nimble_port.c:263-300`) → deadlock.
  Chiamarla da un task applicativo.
- Il task host esce da `nimble_port_run()` e chiama da solo
  `nimble_port_freertos_deinit()` (`EX/blufi/main/blufi_init.c:173-175`).
  Non chiamarla anche da `transportStop`.
- Dopo `nimble_port_deinit()` il DB GATT è perso: al prossimo start vanno
  rifatti `count_cfg` + `add_svcs`.
- `BLE_GAP_EVENT_ADV_COMPLETE` può arrivare durante lo stop: se
  `s_stopping`/`!s_running`, non riavviare l'adv.

### 6.3 Riavvio adv e riconnessione

- `LINK_ESTAB` (status 0) → aggiungi link, **riavvia l'adv** se
  `conn_count < 3` (l'adv legacy si ferma alla connessione).
- `DISCONNECT` → rimuovi link, azzera `subscribed`, riavvia adv e scan,
  riabilita i tentativi verso quell'address dopo un backoff.
- `ADV_COMPLETE` con reason != 0 → riavvia con backoff (3 s → 30 s), non in
  loop stretto.
- Scan: `BLE_GAP_EVENT_DISC_COMPLETE` → riavvia se `s_scanning_desired`.
- Connect fallito (`LINK_ESTAB` con status != 0, oppure `CONNECT` con
  `conn_handle == BLE_HS_CONN_HANDLE_NONE`): rimuovi il pending e riavvia lo
  scan; non ritentare lo stesso address prima di 5 s.

### 6.4 Trappole

- **Doppio init** dopo uno stop fallito: se `nimble_port_stop()` non torna 0,
  non chiamare `deinit` e non marcare `s_running = false`; il prossimo start
  deve riprovare il cleanup, non re-init.
- **Callback dopo lo stop**: `on_sync`/`on_reset`/gap event possono arrivare
  durante il teardown. Controllare `s_running`/`s_stopping` all'inizio di
  ogni callback.
- **Adv riavviata dal callback sbagliato**: se si usa un solo callback per
  scan e adv, un `ADV_COMPLETE` di uno stop volontario non deve riavviare.
- **`ble_hs_cfg` è globale**: impostare i callback una volta; non azzerarli
  tra start/stop senza reimpostarli.
- **NVS**: se l'app non ha inizializzato NVS, `ble_store_config_init()`
  fallisce e le write CCCD possono loggare errori. Verificare l'ordine di
  init nel progetto.

---

## 7. Rischi noti

| # | Rischio | Gravità | Mitigazione |
|---|---|---|---|
| 1 | MTU preferred 256 di default | **bloccante** | `ble_att_set_preferred_mtu(517)` prima dello sync; verificare `ble_att_mtu()` a runtime |
| 2 | ATT tronca in silenzio oltre MTU-3 | **bloccante** | check `len <= mtu-3` prima di ogni notify/write; mai affidarsi al ritorno |
| 3 | `CONNECT` + `LINK_ESTAB` doppi | alta | contare solo `LINK_ESTAB` o dedupe per handle |
| 4 | ANNOUNCE perso prima del CCCD | **bloccante per la scoperta** | inviare su `BLE_GAP_EVENT_SUBSCRIBE`; l'interfaccia non lo espone (§9) |
| 5 | Peer ID assente dal scan response | alta | parametro in `transportStart` (§9); senza, Android deduplica per MAC |
| 6 | Due device si connettono a vicenda | alta | tie-break per address (`ESP32C:2719-2741`) o chiusura deterministica |
| 7 | iOS debug usa UUID testnet `...4B5A` | alta (test) | usare build Release/TestFlight |
| 8 | Adv > 31 byte (nome/TX power) | alta | solo flags + UUID128; check `BLE_HS_EMSGSIZE` |
| 9 | iOS MTU ~185 e frame > 182 | alta | fragment o limite testo; non inviare 256/512 a iOS |
| 10 | Callback host task bloccante | alta | coda, niente NVS/parsing lungo; stack 4096 |
| 11 | Mutex applicativo chiamato sotto lock NimBLE | media | mai tenere un lock proprio mentre si chiama NimBLE; callback possono essere sincroni |
| 12 | ENOMEM msys con 512 byte × 3 peer | media | check `BLE_HS_ENOMEM`, pool più grande, invio sequenziale |
| 13 | Address RPA iOS che ruota | media | non usare l'address come identità persistente; rate-limit |
| 14 | Notify a peer non sottoscritto | media | tracciare `BLE_GAP_EVENT_SUBSCRIBE`; azzerare su disconnect |
| 15 | `ble_gatts_notify_custom` consuma l'mbuf anche in errore | bassa | non riusare/free dopo la chiamata |
| 16 | Pubblici paddati a 256 nel protocollo | **da verificare** | allineare a `AND-PAD`: solo Noise paddato; altrimenti iOS non li riceve |

### 7.1 Indirizzi random

- Su ESP32 l'address pubblico deriva dal MAC ed è stabile: è la scelta più
  semplice (`ble_hs_util_ensure_addr(0)` + `ble_hs_id_infer_auto(0, ...)`,
  `EX/bleprph/main/main.c:466-479`).
- Se si abilita la privacy (`ble_hs_id_set_rnd`, `NIMBLE/ble_hs_id.h:65`),
  l'address cambia e la deduplica per address salta: serve il peer ID.
- iOS usa RPA in continuazione: un reconnect dopo 20 minuti può avere un
  address diverso. Non memorizzare mai `addr` come chiave di peer.
- Nel connect copiare `ble_addr_t` completo, non solo i 6 byte.

### 7.2 iOS che non vede il service

Ordine di controllo:

1. Build iOS **Release**: in DEBUG il UUID è `...4B5A`, non `...4B5C`
   (`IOS/BLEService.swift:11-15`).
2. UUID nel **primary adv**, non solo nel scan response.
3. Adv ≤ 31 byte e `ble_gap_adv_set_fields` con rc 0.
4. Service `PRIMARY`, characteristic con `NOTIFY` e CCCD presente.
5. App in foreground: iOS in background non pubblica il service UUID.
6. iOS cachea il GATT DB: se il service è cambiato su un device già visto,
   serve un `Service Changed` o un riavvio del Bluetooth del telefono.
7. iOS non pubblica service data: il peer ID nel suo adv non c'è, è normale.

### 7.3 Memoria e task

- `CONFIG_BT_NIMBLE_HOST_TASK_STACK_SIZE` default 4096: parsing/firma dentro
  la callback possono sforare. Copiare e accodare.
- msys: 12 blocchi × 256 su S3 (default); un frame da 512 usa ~2–3 blocchi.
  3 peer in burst → `BLE_HS_ENOMEM`. Alzare
  `CONFIG_BT_NIMBLE_MSYS_1_BLOCK_COUNT` o inviare in sequenza con attesa di
  `NOTIFY_TX`.
- Non allocare `os_mbuf` dentro un lock applicativo; non tenere lock mentre si
  aspetta `NOTIFY_TX`.

---

## 8. Test minimi

Prerequisiti: due Cardputer con lo stesso firmware, un Android con l'app
ufficiale (server+client GATT attivi nelle impostazioni debug), un iPhone con
build Release. nRF Connect per ispezionare adv e GATT.

| # | Test | Pass criteria |
|---|---|---|
| T1 | **Adv** con nRF Connect | service `F47B5E2D-...` nel primary; scan response con service data 8 byte; nessun errore `EMSGSIZE` nel log |
| T2 | **Android → Cardputer** | l'app vede il device; il Cardputer riceve ANNOUNCE e MESSAGE; `transportPeerCount()==1`; `transportHasSubscriber()==true` dopo il CCCD |
| T3 | **Cardputer → Android** | messaggio dal Cardputer appare nell'app; notify accettato (`NOTIFY_TX` status 0); nessun troncamento |
| T4 | **Cardputer → Cardputer (direzionale)** | A connesso a B, B connesso ad A, o solo una direzione con tie-break; ANNOUNCE e MESSAGE in entrambi i versi |
| T5 | **MTU** | con Android `ble_att_mtu()==517`; con iOS ~185; il log mostra il valore per link; un frame da 256 verso iOS viene rifiutato, non troncato |
| T6 | **Disconnect/riconnessione** | dopo disconnect il link sparisce, `subscribed=false`, l'adv riparte, la riconnessione funziona entro 10 s |
| T7 | **3 peer** | 2 Cardputer + 1 telefono: 3 link, nessun crash; il 4° tentativo è rifiutato o l'adv è fermo; alla disconnessione di uno, l'adv riparte |
| T8 | **Start/stop ×10** | `transportStart/Stop` ripetuti: nessun doppio init, nessun task host duplicato, nessun adv fantasma, memoria stabile |
| T9 | **Nessun subscriber** | `transportSend` prima del CCCD non invia (o invia e l'app ignora): nessun pacchetto troncato, conteggio coerente |
| T10 | **Adv/scan sotto carico** | con 3 link attivi e scan continuo, MESSAGE in arrivo entro 1 s; nessun watchdog, nessun ENOMEM persistente |
| T11 | **iOS debug (negativo)** | con build Xcode DEBUG il device non compare: conferma della trappola UUID testnet, non un bug del firmware |
| T12 | **Write no-rsp** | l'app Android scrive un ANNOUNCE con `WRITE_TYPE_NO_RESPONSE`: la callback riceve il payload completo, `ctxt->om` non viene trattenuto |

Log da controllare: `esp_log` del componente (rc di ogni API NimBLE),
`adb logcat` lato Android (GATT status, MTU), nRF Connect per la tabella GATT.

---

## 9. Interfaccia: cosa manca (`BitchatTransport.h`)

L'interfaccia attuale è troppo stretta per implementare il README e per
essere sicura su MTU. Punti concreti:

1. **Peer ID per il scan response — mancante.**
   `transportStart(PacketCallback)` non ha il peer ID
   (`BitchatTransport.h:15`), ma il README (§“scan response con il peer ID”)
   e Android (`AND-SRV:396-408`) lo richiedono. Il transport non può chiamare
   `identityEnsure()` senza violare “no protocol logic”. Aggiungere:
   ```c
   bool transportStart(const uint8_t peerId[8], PacketCallback cb);
   // oppure: void transportSetLocalPeerId(const uint8_t peerId[8]);
   ```
   Senza, Android funziona lo stesso (dedupe per MAC), ma il comportamento non
   è quello dichiarato e non sopravvive a un address random.

2. **Evento “peer sottoscritto” — mancante.**
   Il transport conosce `BLE_GAP_EVENT_SUBSCRIBE`, ma l'unica callback è
   `PacketCallback`. Il protocol layer non sa quando inviare l'ANNOUNCE: se lo
   manda su connect, il notify parte prima del CCCD e viene perso
   (`ble_gatts_notify_custom` non filtra). Aggiungere una callback di evento:
   ```c
   enum PeerEvent { PEER_UP, PEER_DOWN, PEER_SUBSCRIBED };
   using PeerCallback = void (*)(PeerEvent ev, uint16_t conn_handle);
   ```
   Minimo indispensabile: `PEER_SUBSCRIBED`, per far partire l'ANNOUNCE.
   `PEER_UP/DOWN` servono alla UI e alla deduplica.
   Non passare il peer ID del protocollo: al momento della sottoscrizione non
   è noto (iOS non mette service data nell'adv); `PEER_SUBSCRIBED` deve solo
   dire “almeno un link è pronto, manda l'ANNOUNCE in broadcast”. Il peer ID
   arriva dopo, dall'ANNOUNCE del peer.

3. **MTU / payload massimo — mancante.**
   `transportSend` non dice al chiamante che il frame non ci sta. NimBLE
   tronca in silenzio (`SRC/ble_att_cmd.c:74`). Con iOS (182) un MESSAGE
   lungo viene corrotto senza errore. Aggiungere almeno:
   ```c
   size_t transportMaxPayload();  // min(ble_att_mtu(conn)-3) sui link ready, 0 se nessuno
   ```
   e far ritornare a `transportSend` un valore distinto (es. `-EMSGSIZE`) o
   il numero di link skippati. In alternativa `transportSend` deve rifiutare
   l'intero invio se il frame non ci sta su **tutti** i link, e il protocollo
   frammenta. Serve anche `transportSendTo(peerId, ...)` se si vuole mandare
   solo ai link capienti; per il broadcast puro basta il minimo.

4. **Semantica di `transportSend` ambigua.**
   “numero di peer che hanno accettato la write/notification”
   (`BitchatTransport.h:19-21`) non è verificabile: notify e write-no-rsp non
   hanno ACK. Documentare “accodato” e non “consegnato”; il chiamante non deve
   assumere consegna.

5. **`transportHasSubscriber()` non è implementabile con una query NimBLE.**
   Non esiste un'API pubblica “is subscribed”; va tenuta una tabella
   aggiornata da `BLE_GAP_EVENT_SUBSCRIBE` e azzerata su disconnect. Se Jonni
   la implementa come “peerCount > 0”, è un falso positivo: dopo la
   disconnessione di un peer sottoscritto continuerebbe a dire true.

6. **Nessuna identità per link.**
   `transportPeerCount()` non basta per deduplicare due link verso lo stesso
   peer (connessione incrociata) né per la UI. Il peer ID del protocollo è
   noto solo dopo l'ANNOUNCE; il transport può esporre l'address, ma è RPA.
   Per lo scope broadcast va bene; se in futuro serve un send direzionale,
   aggiungere un identificatore di link (conn_handle/address) e mapparlo al
   peer ID nel layer protocollo.

7. **Nessun errore di init strutturato.**
   `bool transportStart` perde il motivo (NVS, controller, adv, GATT). Per il
   debug basta un log, ma per la UI “BLE non disponibile” servirebbe un enum.
   Non bloccante.

Proposte minime, in ordine di priorità: (1) peer ID, (2) evento
`PEER_SUBSCRIBED`, (3) `transportMaxPayload` + errore su frame troppo grande.
Sono le tre che cambiano il comportamento osservabile con l'app ufficiale.

---

## 10. Checklist di accettazione (da spuntare sul codice)

### UUID e GATT
- [ ] UUID service/char invertiti correttamente (o `ble_uuid_from_str` su
      variabile statica).
- [ ] Service `PRIMARY`, una characteristic, CCCD **non** dichiarato a mano.
- [ ] Flags `READ|WRITE|WRITE_NO_RSP|NOTIFY`, `min_key_size=0`.
- [ ] `ble_gatts_count_cfg` + `ble_gatts_add_svcs` una volta, prima dello sync.
- [ ] `s_chr_val_handle` salvato e usato nei notify.

### Advertising
- [ ] Primary: flags 0x06 + UUID128 completo; nessun nome/TX power.
- [ ] Scan response: `svc_data_uuid128` = UUID LE + 8 byte peer ID (24 byte).
- [ ] `adv_set_fields` → `adv_rsp_set_fields` → `adv_start`, rc controllati.
- [ ] Intervallo esplicito (100–250 ms), non 0.
- [ ] Adv riavviata su `LINK_ESTAB` e su `DISCONNECT`; non riavviata durante
      `s_stopping`.

### Connessioni
- [ ] `CONFIG_BT_NIMBLE_MAX_CONNECTIONS >= 3` verificato in sdkconfig.
- [ ] Scan attivo (`passive=0`), `filter_duplicates=0`, duty cycle esplicito.
- [ ] `LINK_ESTAB` unico evento di conteggio; `CONNECT` ignorato o dedupe.
- [ ] Connect durante scan gestito (`EBUSY` / opzione
      `BT_NIMBLE_HOST_ALLOW_CONNECT_WITH_SCAN` / cancel+restart).
- [ ] Dedupe per address **con type**, rate-limit 5 s, un connect in volo.
- [ ] Tie-break o chiusura del doppio link incrociato.
- [ ] Centrale: MTU → service → char → CCCD (write con risposta) → ready.
- [ ] Se service/char/CCCD mancano: disconnect immediato.

### Server e invio
- [ ] Access callback copia `ctxt->om` e non lo trattiene.
- [ ] Nessun parsing/firma pesante nella callback.
- [ ] `BLE_GAP_EVENT_SUBSCRIBE` traccia `cur_notify`; `subscribed=false` su
      disconnect.
- [ ] Notify solo ai sottoscritti; `att_handle == s_chr_val_handle`.
- [ ] Check `len <= ble_att_mtu(conn)-3` **prima** di notify/write.
- [ ] `ble_hs_mbuf_from_flat` per peer; mbuf consumato; ENOMEM gestito.
- [ ] Centrale: `ble_gattc_write_no_rsp_flat` sul value handle scoperto.
- [ ] `transportSend` non promette consegna; con frame troppo grande non
      tronca.

### Lifecycle
- [ ] `ble_att_set_preferred_mtu(517)` prima dello sync.
- [ ] Init una volta; `transportStart` idempotente; niente doppio host task.
- [ ] Stop: adv stop → disc cancel → terminate → `nimble_port_stop` →
      `nimble_port_deinit`, da task applicativo.
- [ ] Callback protette da `s_running`/`s_stopping`.
- [ ] Dopo deinit, servizi riregistrati al prossimo start.
- [ ] NVS inizializzato prima di NimBLE/store.

### Comportamento con l'app ufficiale
- [ ] ANNOUNCE inviato dopo `SUBSCRIBE`, non solo su connect.
- [ ] Android: write-no-rsp ricevuta, notify ricevuto, MTU 517.
- [ ] iOS Release: discovery, notify, write; frame ≤ 182 o frammentati.
- [ ] Nessun frame pubblico paddato a 256 (verifica `BitchatProtocol.cpp`).
- [ ] 3 peer, disconnect/riconnessione, start/stop ×10.
