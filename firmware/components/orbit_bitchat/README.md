# orbit_bitchat

Port del protocollo **BitChat** (permissionlesstech/bitchat) su OrbitOS 3.0 /
ESP-IDF 5.4 / NimBLE, per la Cardputer ADV.

Implementa il solo **canale pubblico `#bluetooth`**: ANNOUNCE firmati e
MESSAGE broadcast in chiaro. Non include DM Noise XX, file/voice, Nostr,
relay multi-hop né riassemblaggio dei frammenti.

## Come funziona

- Advertising del service UUID BitChat; scan response = service data `0x21`
  + UUID + **8 byte di peer ID** (come l'app Android).
- L'indirizzo BLE è **random static, stabile, derivato dal peer ID** (non il
  MAC pubblico). Serve: iOS/Android cacheano il database GATT per indirizzo e,
  dopo un cambio di firmware, continuano a usare la tabella vecchia (connect →
  discovery dalla cache → service assente → disconnect 0x13). Con un indirizzo
  nuovo il telefono rifà la discovery. Cambiare peer ID cambia l'indirizzo.
- Il ruolo **central è disabilitato**: la Cardputer non scansiona e non apre
  link; è il telefono a connettersi. Basta per l'interop con l'app; due
  Cardputer tra loro non si collegano da sole (`kEnableCentralRole`).
- GATT server e client NimBLE: write dal telefono → callback, notify verso i
  peer sottoscritti.
- ANNOUNCE firmato Ed25519 con nickname, chiave Noise X25519 e chiave di firma.
- MESSAGE broadcast firmato, testo UTF-8 fino a **80 byte** (frame 174 B, sotto
  l'MTU iPhone ~185: nessuna frammentazione).
- **Immagini** dal canale pubblico: l'app manda un `fileTransfer` (0x22) in
  chiaro, frammentato (0x20). Il firmware riassembla fino a 96 KB in slot da
  512 B, accetta pacchetti **v1 e v2** e DEFLATE raw (app ufficiale) o zlib
  (witchat). I frammenti non compressi sono copiati direttamente dal task
  NimBLE; quelli compressi (il cui header è dentro il DEFLATE) passano da un
  park da 600 B e vengono espansi nel task UI, dove `puff` ha stack.
- Quando l'immagine è completa viene **salvata** in
  `/sd/photos/photo_<id>.jpg` e la chat mostra
  `Foto salvata in /sd/photos`; il BLE **non viene fermato** e il telefono
  resta connesso. La visione successiva è da
  `Strumenti -> Scheda SD -> Sfoglia -> photos`: JPEGDEC legge il file a
  blocchi (17.884 B), quindi non serve un buffer da 41 KB. Le foto progressive
  usano `JPEG_SCALE_HALF` (il quarto di scala di JPEGDEC produce una griglia).
- Nota: i pacchetti FILE v2 degli client attuali non superano il controllo
  Ed25519 del preimage (il frame è strutturalmente valido). Le immagini da un
  peer con ANNOUNCE già verificato vengono accettate con un warning; i MESSAGE
  restano a verifica stretta. Una immagine alla volta.
- Verificato con witchat su PC (COM5): 448×448 da 41.528 B (89 frammenti, 1 da
  deflate) e 800×500 da 17.666 B (38 frammenti, 3 da deflate) salvate, con
  `drop=0`, `save done ok` e `fb=64800`; 448 dopo 800 ancora 89/89. La vista
  riporta `view 224x224` / `view 400x250`, poi `shown`.
- La Cardputer non ha RTC: il primo pacchetto verificato fornisce il clock
  (`clockSynced()`), altrimenti l'ANNOUNCE è rimandato perché l'app scarta
  timestamp con skew > 10 minuti.
- Un MESSAGE è accettato solo da un peer con ANNOUNCE verificato in cache: la
  firma è obbligatoria. Self-ID, dedup (sender+timestamp) e finestra di
  freschezza ±10 minuti bloccano replay e doppioni da link multipli.

## UUID ufficiali

- Service: `F47B5E2D-4A9E-4C5A-9B3F-8E1D2C3A4B5C`
- Characteristic: `A1B2C3D4-E5F6-4A5B-8C9D-0E1F2A3B4C5D`
- CCCD: `00002902-0000-1000-8000-00805f9b34fb`

## Formato pacchetto v1

```
version 1 | type 1 | ttl 1 | timestamp 8 BE | flags 1 | payloadLen 2 BE
senderId 8 | recipientId 8 (se HAS_RECIPIENT) | payload | signature 64
```

Tipi: `ANNOUNCE=0x01`, `MESSAGE=0x02` (gli altri sono rifiutati).
Flags: `HAS_RECIPIENT=0x01`, `HAS_SIGNATURE=0x02`, `IS_COMPRESSED=0x04`.

La firma Ed25519 copre il pacchetto **senza firma**, TTL=0, con padding
PKCS#7 della preimage a 256/512/1024/2048. Sul filo BLE i frame ANNOUNCE e
MESSAGE sono **non padded**: 161 B e 174 B.

I payload in ingresso con `IS_COMPRESSED` sono `[u16 BE dimensione originale]
[raw DEFLATE]` e vengono espansi con `puff` (limite 2048 B decompressi). In
uscita non comprimiamo.

## File

- `src/BitchatProtocol.cpp` — identità, packet, TLV, firma, clock, puff.
- `src/BitchatBle.cpp` — NimBLE: GATT server/client, adv/scan, MTU, CCCD.
- `src/BitchatUi.cpp` — menu/chat, coda RX, limite 80, self-ID e dedup.
- `include/orbit_bitchat/` — API pubblica (`BitchatProtocol.h`,
  `BitchatTransport.h`, `Bitchat.h`).
- `tests/` — suite host (nessun hardware) e `HARDWARE_TEST.md`.

## Build e test

Il componente è incluso da `orbit_app` (menu Bluetooth → BitChat). Build
normale dalla root del firmware:

```
tools/idf.ps1 build
```

Test host, senza ESP32:

```
cd firmware/components/orbit_bitchat/tests
powershell -ExecutionPolicy Bypass -File run_host_test.ps1
```

## Limiti noti

- Solo canale pubblico: niente DM, file, voce, Nostr.
- iPhone: un MESSAGE oltre il suo MTU viene frammentato (`0x20`) dall'app e da
  noi scartato. Con 80 byte di testo non succede; testi più lunghi sì.
- Nessun riassemblaggio frammenti, nessun relay multi-hop.
- La cache GATT del telefono va pulita (BT off/on o "dimentica dispositivo")
  dopo un cambio di service: altrimenti l'app può connettersi e chiudere.
  Con l'indirizzo random-static del firmware questo non serve più; se il peer
  ID viene rigenerato, anche l'indirizzo cambia e la cache decade.
- Clock: sincronizzato una volta per sessione da un peer verificato; un peer
  con orologio errato può falsarlo. Riavviare la chat per risincronizzare.

## Licenza

- Il firmware è **AGPL-3.0** (vedi `LICENSE` nella root).
- `third_party/tweetnacl.*` — TweetNaCl, **public domain** (D. J. Bernstein
  et al., https://tweetnacl.cr.yp.to/), dettagli in
  `third_party/TWEETNACL-LICENSE.txt`.
- `third_party/puff.*` — Mark Adler, licenza **zlib** (notice nel file).
- `third_party/JPEGDEC.*` + `jpeg.inl` — Larry Bank / BitBank Software,
  **Apache-2.0**, notice in `third_party/JPEGDEC-LICENSE.txt`.
- Protocollo e comportamento di riferimento: permissionlesstech/bitchat
  (iOS Unlicense, Android GPL-3.0). Il codice di questo componente vive nel
  repository AGPL-3.0; nessun binario o asset delle app è incluso.
