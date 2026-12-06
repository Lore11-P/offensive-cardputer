> **Stato: design storico.** Log e dimensioni citati sotto sono indicativi; i log reali hanno prefisso `bitchat-ble:` e i frame sono ANNOUNCE 161 B / MESSAGE 174 B.

# BitChat — piano di test hardware (Cardputer ADV + app ufficiale)

Obiettivo: verificare la chat nel canale pubblico mesh (`#bluetooth`) tra
OrbitOS 3.0 e l'app ufficiale BitChat iOS/Android.

Questo documento è scritto per chi ha la scheda in mano. Lore non compila, non
flash e non apre COM5: ogni passo marcato **UMANO** richiede il lead o una
persona presente.

Riferimenti verificati sul sorgente ufficiale (`permissionlesstech/bitchat-android`):
header v1 = 14 byte, `SYNC_TTL_HOPS = 0` per la firma, service/characteristic
UUID uguali a quelli del README del componente, `MAX_NICKNAME_LENGTH = 15`,
soglia frammentazione 512 byte, ciclo di scan 8 s ON / 2 s OFF.
Il canale pubblico nell'app si chiama `mesh #bluetooth` (in alcune versioni è
mostrato solo come `#mesh`): annotare l'etichetta reale, è lo stesso canale.

---

## 0. Stato del worktree — leggere prima di iniziare

Al momento della stesura (2026-12-06) il worktree contiene solo:

```
firmware/components/orbit_bitchat/README.md
firmware/components/orbit_bitchat/include/orbit_bitchat/*.h   (3 header)
firmware/components/orbit_bitchat/third_party/tweetnacl.{c,h}
```

**Mancano e bloccano l'esecuzione:**

| Mancante | Effetto |
|---|---|
| `src/BitchatProtocol.cpp`, `src/BitchatTransport.cpp`, `src/BitchatUi.cpp` | link fallisce |
| `CMakeLists.txt` del componente | IDF non compila il componente |
| voce menu in `orbit_app/src/Home.cpp` (`Bluetooth` → `BitChat`) | non raggiungibile dalla UI |
| `orbit_bitchat` nei `REQUIRES` di `orbit_app/CMakeLists.txt` | header non trovati |
| `tools/` nel worktree | i comandi di build non esistono qui |

Il worktree **non è un repo git** e non contiene il firmware completo. La build
va quindi eseguita nell'albero completo (es.
`C:\Users\utente\Desktop\opencode\cardputer\offensive-cardputer`), dopo aver
portato lì il componente. Chiedere conferma al lead su quale albero usare.

Registrazione attesa (una volta che i file esistono):

```cpp
// orbit_app/src/Home.cpp, dentro runBluetooth()
#include "orbit_bitchat/Bitchat.h"
menu.addItem("BitChat", "chat", [] { orbit_bitchat::runMenu(); });
```

```cmake
# orbit_app/CMakeLists.txt — REQUIRES
... orbit_chat orbit_bitchat orbit_ble ...
```

`sdkconfig` è già compatibile: `CONFIG_BT_NIMBLE_ROLE_CENTRAL=y`,
`CONFIG_BT_NIMBLE_ROLE_PERIPHERAL=y`, `CONFIG_BT_NIMBLE_MAX_CONNECTIONS=3`,
`CONFIG_BT_NIMBLE_EXT_ADV` non impostato. Nessuna modifica necessaria per il
primo test; con `EXT_ADV=n` l'advertising è legacy da 31 byte (vedi §8).

### Contratto di log richiesto

Il tag del componente non è ancora definito. Adottare `bitchat` e queste righe:
sono l'evidenza oggettiva dei test. Se il tag sarà diverso, aggiornare questa
tabella una volta sola.

```
I (t) bitchat: transport start
I (t) bitchat: nimble sync
I (t) bitchat: gatt service registered
I (t) bitchat: adv start connectable=1 itvl=100ms
I (t) bitchat: identity nick=<nick> peer=<16 hex>
I (t) bitchat: connect peer=<mac>
I (t) bitchat: subscribe peer=<mac> cccd=1
I (t) bitchat: mtu peer=<mac> mtu=<n>
I (t) bitchat: clock sync skew_ms=<n>
I (t) bitchat: rx type=<hex> len=<n>
I (t) bitchat: rx announce peer=<16 hex> nick=<nick>
I (t) bitchat: tx type=01 len=<n> rc=<n>
I (t) bitchat: tx type=02 len=<n> rc=<n>
W (t) bitchat: announce bad signature peer=<16 hex>
W (t) bitchat: clock skew too large skew_ms=<n>
E (t) bitchat: notify failed rc=<n>
I (t) bitchat: transport stop
I (t) bitchat: nimble deinit
```

---

## 1. Precondizioni

| # | Requisito | Chi |
|---|---|---|
| 1 | App ufficiale BitChat installata e aggiornata su telefono Android **e** iPhone (almeno uno; due per §9) | UMANO |
| 2 | Bluetooth acceso, permessi concessi: Android 12+ "Dispositivi nelle vicinanze", posizione attiva per lo scan, iOS "Bluetooth" | UMANO |
| 3 | App aperta, nickname impostato e diverso da `ORBIT` (es. `PHONE-A`) | UMANO |
| 4 | Cardputer ADV carica (≥ 50%), cavo USB dati, COM5 libero | UMANO |
| 5 | Telefono a 1–2 m dalla Cardputer, nessun altro BLE chat nelle vicinanze | UMANO |
| 6 | Monitor seriale chiuso prima del flash (un solo processo per COM5) | UMANO |
| 7 | Componente completo e registrato (§0) | LEAD |

Nota: l'app può stare in background su iOS con limitazioni di scan. Per il test
tenere l'app in primo piano; annotare se in background il comportamento cambia.

---

## 2. Build e flash

Dall'albero firmware completo (non da questo worktree, privo di `tools/`):

```powershell
powershell -ExecutionPolicy Bypass -File tools\build_offensive.ps1 -Flash -Port COM5
```

Solo build:

```powershell
powershell -ExecutionPolicy Bypass -File tools\build_offensive.ps1
```

Cosa fa lo script, per interpretare gli errori: build IDF con
`ORBIT_DIAG_SELFTEST=OFF`, patch dell'ELF (`patch_raw_tx.py`), `elf2image`,
flash a `0x10000` + `ota_data_initial.bin` a `0xe000`, poi reset via
`read_mac` con `--after watchdog_reset`.

**Atteso:** ultima riga `OK: ...\orbitos-patched.bin`, nessun `throw`.
Se fallisce: `build fallita` = compilazione; `patch fallita` = ELF;
`flash fallito` = COM5 occupato o scheda non in download mode.

### Boot seriale — cosa controllare

Monitor (115200, `CONFIG_ESPTOOLPY_MONITOR_BAUD=115200`):

```powershell
powershell -ExecutionPolicy Bypass -File tools\idf.ps1 -p COM5 monitor
```

Uscita: `Ctrl+]`.

Atteso all'avvio:

```
I (xxx) orbit: OrbitOS 3.0 IDF boot
I (xxx) orbit: Home
```

Poi, **solo entrando in BitChat** (il BT è init/deinit per sessione, come
`orbit_chat` e `orbit_ble`):

```
I (xxx) bitchat: transport start
I (xxx) bitchat: nimble sync
I (xxx) bitchat: gatt service registered
I (xxx) bitchat: adv start connectable=1 itvl=100ms
I (xxx) bitchat: identity nick=ORBIT peer=xxxxxxxxxxxxxxxx
```

Da verificare:

- [ ] nessun `E`/`W` tra `transport start` e `adv start`;
- [ ] `gatt service registered` presente (se manca, UUID o tabella GATT rotta);
- [ ] `nimble sync` prima di `adv start`;
- [ ] all'uscita dal menu: `transport stop` + `nimble deinit`, e nessun
      task NimBLE ancora vivo (riaprendo il menu deve ripartire senza
      `nimble_port_init rc=...`).

---

## 3. Apertura menu, nickname, stato

Percorso: **Home → Bluetooth → BitChat**.

1. **UMANO** aprire il menu e leggere la schermata BitChat.
2. Verificare che mostri: nickname corrente, stato trasporto
   (`adv: on`, `peer: 0`) e il canale `#bluetooth`.
3. **UMANO** cambiare nickname in `ORBIT-01` (max 15 caratteri ASCII).
4. Uscire e rientrare: il nickname deve restare (NVS `orbit-bitchat`).
5. Riavviare la scheda, rientrare: stesso nickname e stesso `peer=` nei log
   (identità persistente). Se `peer=` cambia a ogni boot, `identityEnsure()`
   non salva o rigenera le chiavi: FAIL.

Atteso subito dopo l'apertura:

```
I (xxx) bitchat: identity nick=ORBIT-01 peer=a1b2c3d4e5f60708
```

---

## 4. Test A / Test B — direzionalità

### Test A — il telefono vede la Cardputer (BLOCCANTE)

**UMANO:** nell'app, lista peer / canale `#bluetooth`. Attendere fino a 15 s
(ciclo scan app 8 s ON + 2 s OFF, connessione entro 5 s).

Atteso:

- [ ] `ORBIT-01` compare nella lista dell'app;
- [ ] il telefono si connette (log `connect peer=<mac>` e `subscribe ... cccd=1`);
- [ ] `mtu peer=<mac> mtu=<n>` con `n >= 23`.

### Test B — la Cardputer vede il telefono (non bloccante per il chat)

Dipende dal ruolo central del trasporto. Atteso:

```
I (xxx) bitchat: rx type=01 len=256
I (xxx) bitchat: rx announce peer=<16 hex> nick=PHONE-A
I (xxx) bitchat: clock sync skew_ms=<n>
```

Se il componente non fa scan/connect come central, il test è **N/A**: non
blocca l'invio, perché è il telefono a connettersi e la connessione GATT è
bidirezionale (write telefono→Cardputer, notify Cardputer→telefono). Blocca
però la lista peer lato Cardputer e la sincronizzazione dell'orologio prima
del primo announce del telefono.

### Servono entrambe le direzioni?

- **Messaggi: sì.** Il test è valido solo se passano sia C→P sia P→C (§5).
- **Inizio connessione: no.** Basta che il telefono si connetta alla Cardputer
  (percorso primario: l'app scansiona il service UUID e connette).
- **Announce: sì, in entrambe le direzioni**, altrimenti il telefono non può
  mostrare il nickname della Cardputer e la Cardputer non ha la clock sync.
- **Scan della Cardputer: consigliato, non bloccante** in questa versione.

Regola pratica: se A passa e B è N/A, procedere comunque a §5. Se A fallisce,
fermarsi: senza connessione non c'è chat.

---

## 5. Messaggi bidirezionali

### M1 — Cardputer → telefono

**UMANO:** nella chat della Cardputer scrivere `ping-01`, inviare (ENTER).

Atteso:

- [ ] schermo Cardputer: il messaggio compare nella chat locale;
- [ ] log: `tx type=02 len=256 rc=1` (o `rc=` = numero peer sottoscritti);
- [ ] app: bolla `ping-01` con nickname `ORBIT-01` nel canale `#bluetooth`;
- [ ] latenza percepita ≤ 2 s (tipico 100–500 ms; l'app ha un tick outbox di 2 s,
      non allarmarsi fino a 3 s);
- [ ] nessun `notify failed`.

`len=256` è atteso per un testo fino a ~167 caratteri (vedi §6 L1/L2).
Se `len` è 256 ma `rc=0`: nessun peer sottoscritto → CCCD mancante.
Se compare `notify failed rc=...`: MTU troppo basso o characteristic senza
`NOTIFY`.

### M2 — telefono → Cardputer

**UMANO:** dall'app inviare `pong-01`.

Atteso:

```
I (xxx) bitchat: rx type=02 len=256
I (xxx) bitchat: rx announce ...            (la prima volta)
```

- [ ] il testo compare sullo schermo della Cardputer con il nickname del
      telefono (`PHONE-A`);
- [ ] nessun carattere di padding/`\0` visibile in coda;
- [ ] latenza ≤ 2 s;
- [ ] nessun crash o reset (controllare che il boot non riparta).

### M3 — round trip

Inviare 5 messaggi alternati. Atteso: 5 bolle su ciascun lato, nell'ordine,
nessun duplicato. Un duplicato indica echo del proprio pacchetto o relay
scorretto.

---

## 6. Robustezza

### R1 — Uscita e rientro dal menu

Uscire da BitChat, rientrare, inviare un messaggio.

Atteso: nuova sessione NimBLE pulita, messaggio consegnato.
**Trappola:** l'app può continuare a mostrare la Cardputer per fino a 3 minuti
(`STALE_PEER_TIMEOUT_MS = 180000`) dopo l'uscita. Non interpretarlo come
"ancora connessa": verificare i log `transport stop` / `nimble deinit`.

### R2 — Riconnessione dopo perdita di range

Allontanare il telefono oltre 10–15 m (o mettere in modalità aereo 10 s) e
riavvicinarlo.

Atteso: riconnessione entro ~5 s (`CONNECTION_RETRY_DELAY_MS = 5000`, max 3
tentativi lato app), poi messaggio consegnato. Se serve riaprire il menu
BitChat per ripartire, è un limite accettabile ma va annotato.

### D1 — Doppio peer

Due telefoni connessi contemporaneamente (max 3 connessioni).

Atteso:

- [ ] Cardputer mostra 2 peer;
- [ ] un messaggio inviato dalla Cardputer arriva a entrambi;
- [ ] `rc=2` nel log `tx`;
- [ ] nessun crash con notifiche a due peer.

### L1 — Messaggio da 220 caratteri (LIMITE NOTO)

Matematica del formato, da usare come criterio:

```
pacchetto = header 14 + sender 8 + TLV messaggio 3 + testo N + firma 64
          = 89 + N byte non padded
N <= 167  -> 256 byte (1 write/notify)
N >= 168  -> 512 byte
220       -> 309 non padded -> 512
```

La costante dell'app è `FRAGMENT_SIZE_THRESHOLD = 512`; il confronto esatto
(`>=` o `>`) va verificato sulla versione installata. In pratica: un pacchetto
da 512 byte è al limite e può essere frammentato. Il test L2 distingue i due
casi.

Conseguenze attese in v1 (nessuna frammentazione implementata):

- **P→C:** l'app spezza il messaggio in `FRAGMENT` (`0x20`). La Cardputer
  probabilmente lo scarta o mostra testo parziale. **FAIL atteso**, non un
  bug nuovo.
- **C→P:** notifica da 512 byte richiede MTU ≥ 515. Android può negoziarlo,
  iOS tipicamente no. Su iPhone **FAIL atteso**.

Criteri:

- se la frammentazione è implementata: messaggio completo e identico sui due
  lati = PASS;
- se non è implementata: la Cardputer deve rifiutare con un messaggio UI
  chiaro ("testo troppo lungo, max 167") e **non** troncare in silenzio, non
  corrompere il testo, non andare in crash. Questo è il PASS minimo per il
  rilascio; il resto è limite documentato.

### L2 — Confine 167/168 caratteri

Inviare un messaggio di 167 caratteri (atteso `len=256`) e uno di 168
(atteso `len=512`).

Atteso: il primo passa sempre; il secondo segue il criterio L1. Serve a
distinguere un bug di lunghezza da un problema di frammentazione.

---

## 7. Cattura log e comandi esatti

Monitor interattivo:

```powershell
powershell -ExecutionPolicy Bypass -File tools\idf.ps1 -p COM5 monitor
```

Cattura su file (chiudere prima il monitor; un solo processo per COM5):

```powershell
$py = 'C:\Users\utente\.espressif\python_env\idf5.4_py3.12_env\Scripts\python.exe'
New-Item -ItemType Directory -Force .\logs | Out-Null
& $py -m serial.tools.miniterm COM5 115200 |
    Tee-Object -FilePath .\logs\bitchat-run1.log
```

Se `miniterm` non è disponibile nell'env IDF, usare il monitor e trascrivere
le righe chiave: per il verdetto bastano quelle.

Righe chiave da incollare nel report:

```
transport start | nimble sync | gatt service registered | adv start
connect | subscribe | mtu
clock sync | rx announce | tx type=01 | announce bad signature
rx type=02 | tx type=02 | notify failed | transport stop | nimble deinit
```

Controlli sul log:

- [ ] `rx type=01 len=256` (announce) e `rx type=02 len=256` (testo corto);
- [ ] `mtu >= 259` per annunci da 256 byte in notify; annotare il valore reale;
- [ ] `clock sync` prima del primo `tx type=01`;
- [ ] nessun `bad signature` in condizioni normali;
- [ ] nessun `notify failed`;
- [ ] nessun reboot (`OrbitOS 3.0 IDF boot` che ricompare).

---

## 8. Criteri PASS/FAIL e bug comuni

### Verdetto

| Esito | Condizione |
|---|---|
| **PASS** | Test A + M1 + M2 passano; R1 passa; nessun crash; L1 rispettato (consegna o rifiuto esplicito) |
| **PASS con riserve** | A + M1 + M2 passano, ma B è N/A o L1 è limite documentato |
| **FAIL** | A fallisce, oppure M1/M2 non consegnano, oppure crash/reboot, oppure nome/peer sbagliato |

Un test non eseguito si scrive **NON ESEGUITO**, mai PASS.

### Bug comuni da cercare (in ordine di probabilità)

1. **UUID 128-bit in byte order sbagliato.** NimBLE usa array little-endian:
   copiare la stringa UUID così com'è rende il service invisibile all'app.
   Sintomo: lo scanner dell'app non trova mai la Cardputer, ma i log dicono
   `adv start`.
2. **Adv legacy da 31 byte.** Con `EXT_ADV=n`, flags (3) + UUID 128-bit (18)
   + service data/peer ID (2+8) + header AD supera 31. Serve dividere tra
   advertising e scan response. Sintomo: la Cardputer appare senza peer ID,
   l'app non connette.
3. **MTU.** Default 23 → notify max 20 byte. Un announce da 256 byte non
   parte. Sintomo: `notify failed rc=<n>` (codice NimBLE `BLE_HS_EMSGSIZE`,
   il valore numerico dipende dall'API: fidarsi del simbolo, non del numero) o
   peer muto. Registrare `mtu` negoziato; sotto 259 il TX da 256 byte non può
   funzionare.
4. **Clock skew.** La Cardputer non ha RTC: al boot il timestamp è 1970 o
   uptime. L'app scarta announce con skew eccessivo (il README del componente
   dice 10 minuti; confermare sulla versione installata). Sintomo: connessione
   sì, ma la Cardputer non compare tra i peer. Deferire/ritentare l'announce
   dopo la prima `clock sync`.
5. **Firma Ed25519.** Preimmagine = pacchetto senza firma, TTL forzato a 0,
   padding applicato, flag `HAS_SIGNATURE` non ancora impostato. Un byte
   diverso (TTL 7, lunghezza, padding) = firma valida per noi, invalida per
   l'app. Sintomo: `announce bad signature` lato nostro o peer assente lato app.
6. **Formato chiave Ed25519.** TweetNaCl usa secret key da 64 byte; libsodium
   spesso 32 byte di seed. Mescolarli produce firme che non verificano.
7. **peerID.** Deve essere `SHA256(noisePub)[0..7]`, non la chiave di firma.
   Se il peer ID in advertising non corrisponde a quello nell'announce, l'app
   non associa il peer.
8. **Service data peerID.** L'app si aspetta il peer ID nel service data
   dell'advertising; se manca o è in un AD type diverso, la discovery fallisce
   anche con UUID corretto.
9. **Proprietà characteristic.** Serve `WRITE` **e** `WRITE_NR` **e**
   `NOTIFY`. Se manca `WRITE_NR`, il telefono che scrive senza risposta non
   riceve errore ma il dato non arriva. Sintomo: M2 muto, M1 funziona.
10. **Versione pacchetto v2.** L'app Android supporta v1 e v2 (header 16 byte,
    lunghezza 4 byte, route opzionale). Se invia v2 e il parser è solo v1,
    tutto viene scartato. Sintomo: `rx type=` con valori strani o `parse
    failed`. Catturare i primi 16 byte esadecimali e annotare `version`.
11. **Compressione DEFLATE.** `IS_COMPRESSED=0x04`; l'app comprime sopra i
    100 byte se conviene. Un announce con chiavi casuali di solito non
    comprime, un testo lungo sì. Senza `inflate` il pacchetto va scartato in
    modo pulito, non interpretato come testo.
12. **Echo/loop.** La Cardputer non deve rimandare al mittente il pacchetto
    ricevuto né rifirmarlo. Sintomo: doppie bolle, o messaggi attribuiti a
    `ORBIT-01` invece che al telefono.
13. **Doppio proprietario NimBLE.** `orbit_ble` e `orbit_chat` spengono lo
    stack all'uscita; se un altro modulo lo tiene acceso, il secondo
    `nimble_port_init` fallisce. Sintomo: `transport start` seguito da errore
    alla seconda apertura.

---

## 9. Secondo telefono e relay

### S1 — Due telefoni, OS diversi

Checklist:

- [ ] telefono A Android, telefono B iOS (o due Android se iOS non disponibile);
- [ ] nickname distinti (`PHONE-A`, `PHONE-B`), nessuno dei due `ORBIT-01`;
- [ ] entrambi in primo piano, permessi OK, entro 2 m;
- [ ] entrambi compaiono nella lista della Cardputer e viceversa;
- [ ] la Cardputer invia e entrambi ricevono (`tx rc=2`);
- [ ] A invia: la Cardputer riceve e B riceve;
- [ ] B invia: la Cardputer riceve e A riceve;
- [ ] nessun crash, nessun duplicato, ordine stabile.

### S2 — Relay: identità del mittente

Con A e B connessi alla Cardputer, A invia `relay-A-01`.

Atteso:

- [ ] B mostra `relay-A-01` con nickname **`PHONE-A`**, non `ORBIT-01`;
- [ ] la Cardputer inoltra il pacchetto originale con TTL decrementato, senza
      rifirmarlo come proprio;
- [ ] la Cardputer mostra il messaggio una sola volta;
- [ ] A non riceve il proprio messaggio indietro.

Se B vede `ORBIT-01`, la Cardputer ha rifirmato: FAIL di relay (ma il chat
diretto può comunque passare).

### S3 — TTL e dedup

- [ ] un pacchetto con TTL 0 non viene inoltrato;
- [ ] lo stesso messaggio ricevuto due volte produce una sola bolla;
- [ ] dopo 10 messaggi incrociati non ci sono duplicati né crescita evidente
      di memoria (se disponibile, leggere heap libero prima/dopo).

### Limiti dichiarati (non testare come se dovessero passare)

Fuori scope in questa versione, da README: messaggi privati Noise XX,
file/voice, Nostr, geohash, relay multi-hop oltre il singolo salto.
Se il test li tocca, il risultato atteso è "non supportato", non FAIL.

---

## 10. Report da compilare

```
Data/ora:
Commit o build:
Scheda: Cardputer ADV  MAC:
App: BitChat <versione>  OS: Android/iOS <versione>
Canale mostrato dall'app: #bluetooth / #mesh / altro
Nickname Cardputer:            Nickname telefono:

P0 build:            PASS / FAIL   note:
B1 boot+adv:         PASS / FAIL   note:
T1 telefono vede:    PASS / FAIL   note:
T2 Cardputer vede:   PASS / FAIL / N/A
T3 clock sync:       PASS / FAIL   skew_ms:
T4 announce accettato: PASS / FAIL
M1 C->P:             PASS / FAIL   len/rc:
M2 P->C:             PASS / FAIL   len:
M3 round trip:       PASS / FAIL   duplicati:
R1 esci/rientra:     PASS / FAIL
R2 riconnessione:    PASS / FAIL
D1 doppio peer:      PASS / FAIL / N/A
L1 220 char:         PASS / LIMITE / FAIL
L2 167/168:          PASS / FAIL
S1 due telefoni:     PASS / FAIL / N/A
S2 relay identità:   PASS / FAIL / N/A
S3 TTL/dedup:        PASS / FAIL / N/A

MTU negoziato:
Versione pacchetto ricevuta (byte 0): 01 / 02
Primi 16 byte del primo pacchetto rx:
Log allegato:
Verdetto: PASS / PASS con riserve / FAIL
```

---

## Cosa serve dal lead

1. Completare il componente (`src/`, `CMakeLists.txt`) e registrarlo in
   `Home.cpp` + `REQUIRES`: senza questo la build non esiste.
2. Confermare **quale albero** compilare: questo worktree non ha `tools/` né
   il firmware completo.
3. Adottare il contratto di log di §0 (o comunicare il tag reale).
4. Eseguire build/flash e aprire COM5: Lore non tocca la porta.
5. Fornire i telefoni e l'app installata; servono due persone per il test
   relay e per osservare app e scheda insieme.
6. Decidere se la frammentazione (`FRAGMENT 0x20`) è in scope. Se non lo è,
   il limite pratico è ~167 caratteri e L1 va accettato come limite
   documentato, non come PASS pieno.
7. Riportare la versione esatta dell'app e l'etichetta del canale: cambiano
   tra release e incidono sui criteri di accettazione.
