# BitChat v1 — casi limite e vettori sintetici

Test di protocollo per `orbit_bitchat`, eseguibili senza device, senza
firmware e senza COM5.

```powershell
# tutto: validatore + crypto + BitchatProtocol.cpp + confronto col client ufficiale
powershell -ExecutionPolicy Bypass -File tests\run_host_test.ps1

# un solo pacchetto
python tests\verify_packet.py --hex 01010700...
python tests\verify_packet.py packet.hex          # una riga hex per pacchetto

# rigenera i vettori in una cartella
python tests\verify_packet.py --gen tests\vectors
```

Nessun vettore è copiato da CAB/PCAP: sono tutti costruiti da `verify_packet.py`
con chiavi deterministiche (`SEED_A`) e firma Ed25519 reale. Quello che ogni caso
dimostra è scritto nella colonna "prova".

## Regole del protocollo codificate nei test

Sono le regole del client ufficiale, non un'interpretazione:

| Regola | Fonte |
|---|---|
| header v1 = `version u8, type u8, ttl u8, ts u64 BE, flags u8, len u16 BE` (14 B) | `BinaryProtocol.kt` `HEADER_SIZE_V1` |
| flags `0x01` recipient, `0x02` signature, `0x04` compressed, `0x08` route (solo v2) | `BinaryProtocol.Flags` |
| blocco = il più piccolo di 256/512/1024/2048 con **`n + 16 <= blocco`** | `MessagePadding.optimalBlockSize` |
| padding applicato **solo se servono 1..255 byte** | `MessagePadding.pad` + `encode` |
| preimage firma = pacchetto con **TTL=0**, senza firma, paddato al blocco della dimensione *senza* firma | `toBinaryDataForSigning` |
| `peerID = SHA256(noisePub)[0..7]` | `Identity` / README |
| ANNOUNCE = TLV `0x01` nickname, `0x02` noisePub, `0x03` signPub, lunghezza 1 byte | `Packets.swift` `AnnouncementPacket` |
| decoder ufficiale tollera un byte di tipo TLV finale spaiato | `allowTrailingHeaderRemainder: true` |
| decoder ufficiale ignora i byte oltre il frame dichiarato (padding compreso) | `decodeCore`: `raw.size >= expectedSize` |

Le due conseguenze meno intuitive, entrambe coperte dai vettori:

1. **Il preimage della firma non ha la stessa lunghezza del pacchetto.** Mancano
   64 byte di firma, quindi può stare in un blocco più piccolo. Un MESSAGE da
   220 byte è 512 B sul filo ma la firma copre **250 byte** (`MESSAGE_220`).
2. **Non tutti i pacchetti sono paddati.** Per `n` in 241..256, 497..768,
   1009..1792 il padding richiesto supera 255 byte e l'encoder ufficiale invia il
   frame nudo. Un controllo `len % 256 == 0` scarta pacchetti validi.

## Casi

`fw` = cosa deve rispondere `parseIncoming()`. Non sempre coincide con "il client
ufficiale lo accetta": per i pacchetti diretti o di tipo sconosciuto la risposta
corretta è *ignorare*, cioè `false`.

### Struttura e padding

| Caso | Byte | Prova | atteso | fw |
|---|---|---|---|---|
| `announce_min` | 256 | announce firmato minimo, blocco 256 con pad 99 | ok | accept |
| `announce_orbit` | 256 | nickname di default, timestamp corrente | ok | accept |
| `announce_unpadded` | 157 | frame esatto senza padding: il decoder ufficiale lo accetta | warn `UNPADDED` | accept |
| `announce_bad_pad_zero` | 256 | ultimo byte 0x00: PKCS#7 illegale, ma i byte oltre il frame sono ignorati | warn `PAD_BYTES` | accept |
| `message_unpadded_250` | 250 | payload 164 B → serve un pad di 262 > 255, quindi **niente padding** | ok | accept |
| `header_truncated` | 20 | meno dei 22 B minimi (header + sender) | error `HDR_TRUNC` | reject |
| `len_huge` | 256 | `payloadLen = 0xFFFF` con 256 B sul filo | error `LEN_OVERRUN` | reject |
| `v2_packet` | 256 | header v2 da 16 B con lunghezza u32: un parser v1 deve fermarsi, non leggere a caso | error `VERSION` | reject |

### TLV dell'ANNOUNCE

| Caso | Prova | atteso | fw |
|---|---|---|---|
| `announce_nick_empty` | TLV `0x01` con lunghezza 0: il client ufficiale produce `""`, non rifiuta | warn `NICK_EMPTY` | accept |
| `announce_nick_255` | nickname da 255 B: `Identity::nickname` è `char[16]`, va troncato senza overflow | warn `NICK_TOO_LONG` | accept |
| `announce_tlv_truncated` | TLV dichiara 255 B ma ne restano 10: il parser non deve leggere oltre il payload | error `TLV_OVERRUN` | reject |
| `announce_trailing_type_byte` | un solo byte di tipo in coda: il decoder ufficiale lo ignora | ok | accept |

### Identità e firma

| Caso | Prova | atteso | fw |
|---|---|---|---|
| `announce_sig_bad` | un bit ribaltato nella firma | error `SIG_INVALID` | reject |
| `announce_peerid_mismatch` | firma valida ma `sender != SHA256(noisePub)[0..7]`: spoofing dell'identità | error `PEERID_MISMATCH` | reject |
| `announce_unsigned` | ANNOUNCE senza `HAS_SIGNATURE` | error `SIG_MISSING` | reject |
| `message_sig_bad_unknown` | MESSAGE con firma rotta da un peer **mai annunciato** | error `SIG_INVALID` | reject |
| `message_unsigned_unknown` | MESSAGE senza firma da un peer mai annunciato | error `SIG_MISSING` | reject |
| `announce_ts_stale` | timestamp 2024: entrambi i client rifiutano oltre 10 minuti di skew | error `TS_SKEW` | reject |

### MESSAGE e destinatari

| Caso | Prova | atteso | fw |
|---|---|---|---|
| `message_220` | esattamente `kMaxText`, deve entrare in `text[221]` | ok | accept |
| `message_221` | un byte oltre: `strncpy`/`memcpy` ingenuo sfora di 1 | warn `TEXT_TOO_LONG` | accept |
| `message_broadcast_ff` | `HAS_RECIPIENT` + `0xFF x8`: broadcast, non "non per me" | ok | accept |
| `message_broadcast_none` | broadcast senza campo recipient: l'altra codifica legale | ok | accept |
| `message_direct_other` | pacchetto diretto per un terzo: si parsifica, non si mostra | ok | **reject** |
| `message_utf8_invalid` | byte di continuazione isolato: niente crash nella UI | warn `UTF8_INVALID` | accept |
| `unknown_type` | tipo `0x33`: il client lo decodifica e lo ignora | warn `TYPE_UNKNOWN` | **reject** |
| `message_compressed_flag` | `IS_COMPRESSED` con payload deflate | warn `FLAG_COMPRESSED` | accept |

## Buchi trovati (attesi, confermati dal runner)

Il runner stampa `firmware=... official=...` per ogni divergenza. Oggi sono 4.

### 1. Firma dei MESSAGE non verificata se il peer non è in cache — alta

`src/BitchatProtocol.cpp:716`

```cpp
if (packet.signature != nullptr && cached.found) { ... verifyPacket ... }
```

Se il sender non è nella cache dei 16 peer, la firma non viene guardata *e* un
MESSAGE senza firma passa comunque. Il campo `sender` è controllato
dall'attaccante, quindi chiunque può scrivere nel canale pubblico fingendo un
peerID non ancora visto. Il client ufficiale verifica ogni pacchetto e scarta i
non firmati: `message_unsigned_unknown` e `message_sig_bad_unknown` devono
diventare `false`.

Nota: `cached.found == false` è anche il caso normale all'avvio, prima che
arrivino gli ANNOUNCE — non è un caso remoto.

### 2. I pacchetti compressi vengono scartati — alta (compatibilità)

`src/BitchatProtocol.cpp:287`

L'app comprime i payload con `data.size >= COMPRESSION_THRESHOLD_BYTES` (100),
quindi ogni messaggio di 100..220 byte arriva con `IS_COMPRESSED` e viene
buttato via qui. La lunghezza dichiarata include i 2 byte di dimensione
originale che precedono il deflate. Con `kMaxText = 220` si perde più della metà
dei messaggi reali, non un caso di confine.

Serve `inflate` (zlib/miniz) oppure un limite esplicito nel README: "i messaggi
da 100 byte in su non sono supportati". Il test `message_compressed_flag` copre
il flag, non il deflate vero.

### 3. Un byte di tipo TLV in coda fa rifiutare l'ANNOUNCE — bassa

`src/BitchatProtocol.cpp:270`

`return pos == len && ...` è più severo di
`allowTrailingHeaderRemainder: true`. Nessun client noto emette quel byte oggi,
ma un ANNOUNCE valido può essere scartato. `announce_trailing_type_byte`.

### 4. Regola della preimage: verificata corretta

`verifyPacket` e `buildSignedPacket` usano entrambi TTL 0 nella preimage, e il
runner lo conferma: le firme prodotte dal firmware verificano con le regole
ufficiali, inclusa la preimage da 250 byte del messaggio da 220. Resta qui come
promemoria: è il punto in cui un refactor romperebbe la compatibilità in modo
silenzioso (il device vedrebbe i propri pacchetti, l'app no). I vettori
`announce_min` e `announce_orbit` lo bloccano.

## Rischi non coperti dai test (letti nel codice)

| Rischio | Dove | Perché conta |
|---|---|---|
| ANNOUNCE inviato prima della sincronizzazione dell'orologio | `buildSignedPacket` usa `nowMs()` senza controllare `clockSynced()` | senza RTC `nowMs()` è l'uptime: timestamp 1970, il client lo rifiuta per skew. Il device non compare nell'app finché non riceve un pacchetto — e per riceverlo deve già essere connesso. |
| Ogni pacchetto in uscita ha `HAS_RECIPIENT` + `0xFF x8`, anche l'ANNOUNCE | `BitchatProtocol.cpp:369-371` | gli ANNOUNCE ufficiali hanno `recipientID = nil`. Da verificare sul device: se l'app tratta "recipient presente" come "non per me", il device è invisibile. Il test non può deciderlo senza catturare un pacchetto dall'app. |
| Payload MESSAGE = UTF-8 nudo | `parseIncoming` → `copyDisplayText` | assunto non verificato contro l'app corrente: se il MESSAGE pubblico usa un TLV (come `PrivateMessagePacket`), la UI mostra bytes binari. Da confermare con una cattura reale. |
| Skew non applicato ai MESSAGE | `BitchatProtocol.cpp:661` | solo la finestra 2024..2100; un messaggio vecchio viene mostrato come attuale. Il client ufficiale applica 10 minuti anche qui. |
| `peerNickname` restituisce un puntatore dentro la cache dopo aver rilasciato il lock | `BitchatProtocol.cpp:736-748` | `cachePeer` può sovrascrivere il buffer mentre la UI lo legge, e un peer può essere sostituito. Copia in un buffer del chiamante. |
| Cache di 16 peer, mai persistita, senza scadenza | `kMaxPeers`, `g_peers` | su un canale affollato i peer nuovi non entrano: niente nickname e (con il bug 1) niente verifica. |
| 512 B su BLE con MTU 23 | `transportSend` | un frame da 512 B richiede MTU esteso o long write; non testabile qui. |
| Nessun test su `identityLoad/Ensure`, NVS, reboot, `esp_fill_random` | — | fuori dal perimetro host: serve il device. |

## Cosa non è coperto

- interoperabilità reale con l'app iOS/Android (l'unico oracolo vero);
- deflate vero (manca un decompressore nel firmware);
- TLV `0x04` directNeighbors, `0x05` capabilities, `0x06` bridgeGeohash;
- pacchetti v2, FRAGMENT, FILE_TRANSFER, VOICE_FRAME, Noise XX;
- BLE: MTU, notifiche, riconnessione, advertising con peerID;
- persistenza NVS e comportamento dopo reboot;
- concorrenza tra host NimBLE e UI sulla cache peer.

## Nota sui vettori salvati

I vettori "live" usano `time.time()` al momento della generazione. Un `.hex`
salvato e rianalizzato dopo più di 10 minuti produce `TS_SKEW`, che è il
comportamento corretto del protocollo: rigenerare con `--gen` prima dell'uso.
