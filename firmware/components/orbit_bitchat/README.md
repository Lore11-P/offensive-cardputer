# orbit_bitchat

Port del protocollo **BitChat** (permissionlesstech/bitchat) su OrbitOS 3.0 /
ESP-IDF 5.4 / NimBLE, per la Cardputer ADV.

## Obiettivo

Compatibilità con l'app ufficiale BitChat iOS/Android sul canale pubblico
`#bluetooth`:

- advertising del service UUID BitChat e scan response con il peer ID;
- GATT service/characteristic ufficiali, write/notify;
- ANNOUNCE firmato Ed25519 con nickname, chiave Noise X25519 e chiave di firma;
- MESSAGE broadcast in chiaro (UTF-8) firmato;
- sincronizzazione dell'orologio dal primo pacchetto ricevuto, perché la
  Cardputer non ha RTC e l'app rifiuta ANNOUNCE con skew > 10 minuti.

Non incluso in questa prima versione: messaggi privati Noise XX, file/voice,
Nostr, relay multi-hop, geohash.

## UUID ufficiali

- Service: `F47B5E2D-4A9E-4C5A-9B3F-8E1D2C3A4B5C`
- Characteristic: `A1B2C3D4-E5F6-4A5B-8C9D-0E1F2A3B4C5D`
- CCCD: `00002902-0000-1000-8000-00805f9b34fb`

## Formato pacchetto v1

```
version 1 | type 1 | ttl 1 | timestamp 8 BE | flags 1 | payloadLen 2 BE
senderId 8 | recipientId 8 (se HAS_RECIPIENT) | payload | signature 64
padding PKCS#7 a 256/512/1024/2048
```

Tipi: `ANNOUNCE=0x01`, `MESSAGE=0x02`, `NOISE_HANDSHAKE=0x10`,
`NOISE_ENCRYPTED=0x11`, `FRAGMENT=0x20`.

Flags: `HAS_RECIPIENT=0x01`, `HAS_SIGNATURE=0x02`, `IS_COMPRESSED=0x04`.

La firma Ed25519 copre il pacchetto senza firma, con TTL=0 e padding
applicato (`toBinaryDataForSigning` ufficiale).

## File

- `BitchatProtocol.*` — identità, packet, TLV, firma, clock.
- `BitchatTransport.*` — NimBLE GATT server/client, adv/scan.
- `BitchatUi.cpp` — menu/chat sulla Cardputer.
- `third_party/tweetnacl.*` — Ed25519/X25519/SHA-256 (public domain).
