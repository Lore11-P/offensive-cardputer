> **Stato: design storico.** Implementazione e stato reale: `README.md` e `src/`. Dove qui si citano 220 byte o frame padded 256/512, vale il README: testo max **80 B**, ANNOUNCE **161 B**, MESSAGE **174 B**, non padded.

# Controllo protocollo BitChat — `orbit_bitchat`

Checklist di verifica per il canale pubblico `#bluetooth`. Ogni voce è verificabile
contro le fonti qui sotto o contro i vettori della sezione 8. Le voci `[ ]` vanno
spuntate solo con evidenza (test o cattura), non "a lettura".

Stato: **pre-implementazione**. Da rieseguire integralmente quando Micael/Jonni
dichiarano finito il codice.

---

## 0. Fonti (pin ai commit, non `main`)

| Tag | File | Commit |
|-----|------|--------|
| `[A]` | `bitchat-android/.../protocol/BinaryProtocol.kt` | `b1d754870f9adad7fd7cb5004ad465a139a679ad` |
| `[V]` | `bitchat-android/.../mesh/AnnouncementIdentityValidator.kt` | `b1d754870f9adad7fd7cb5004ad465a139a679ad` |
| `[N]` | `bitchat-android/.../noise/NoisePeerIdentity.kt` | `b1d754870f9adad7fd7cb5004ad465a139a679ad` |
| `[S]` | `bitchat/.../Protocols/Packets.swift` | `e6f1b874a206abb55d99c0a4c8f7930c09466d73` |
| `[P]` | `bitchat/.../BitFoundation/MessagePadding.swift` | `e6f1b874a206abb55d99c0a4c8f7930c09466d73` |
| `[K]` | `bitchat/.../BitFoundation/BitchatPacket.swift` | `e6f1b874a206abb55d99c0a4c8f7930c09466d73` |
| `[W]` | `bitchat/docs/wire-format-test-vectors.json` | `e6f1b874a206abb55d99c0a4c8f7930c09466d73` |
| `[B]` | `bitchat/.../Services/BLE/BLEOutboundPacketPolicy.swift` | `e6f1b874a206abb55d99c0a4c8f7930c09466d73` |
| `[J]` | `bitchat-android/.../mesh/SecurityManager.kt` | `b1d754870f9adad7fd7cb5004ad465a139a679ad` |
| `[M]` | `bitchat-android/.../mesh/MeshCore.kt` | `b1d754870f9adad7fd7cb5004ad465a139a679ad` |
| `[X]` | `bitchat-android/.../mesh/MessageHandler.kt` | `b1d754870f9adad7fd7cb5004ad465a139a679ad` |
| `[T]` | `bitchat-android/.../mesh/BLEPacketPaddingPolicy.kt` | `b1d754870f9adad7fd7cb5004ad465a139a679ad` |
| `[I]` | `bitchat-android/.../model/IdentityAnnouncement.kt` | `b1d754870f9adad7fd7cb5004ad465a139a679ad` |
| `[C]` | `bitchat-android/.../protocol/CompressionUtil.kt` | `b1d754870f9adad7fd7cb5004ad465a139a679ad` |
| `[E]` | `LASM3/bitchat-esp/main/bitchat_protocol.cpp` | `876e661a673f2400bf4aa03ecd0edab035617550` |

Base URL: `https://raw.githubusercontent.com/permissionlesstech/bitchat[-android]/<commit>/...`.
`[E]` non è una fonte normativa: è solo un riferimento C++ da confrontare, non da copiare
(vedi §7, voci E1–E3).

---

## 1. Header v1 esatto

- [ ] **H1** `version = 0x01` all'offset 0. Un frame con versione ≠ 1 e ≠ 2 va scartato
  senza leggere oltre (`[A]` 431-432). `orbit_bitchat` deve emettere solo v1.
- [ ] **H2** Layout e offset, interi multi-byte **big-endian** (`[A]` 71-84, 299-332):

  | Off | Size | Campo |
  |-----|------|-------|
  | 0 | 1 | version = `0x01` |
  | 1 | 1 | type (`0x01` announce, `0x02` message) |
  | 2 | 1 | ttl (wire: `7`) |
  | 3 | 8 | timestamp Unix **ms**, u64 BE |
  | 11 | 1 | flags |
  | 12 | 2 | payloadLength, u16 BE |
  | 14 | 8 | senderID |
  | 22 | 8 | recipientID *(solo se flag `0x01`)* |
  | 22 \| 30 | N | payload *(30 con recipient, 22 senza)* |
  | dopo payload | 64 | signature *(solo se flag `0x02`)* |

- [ ] **H3** `payloadLength` conta il payload **così com'è sul filo**: se
  `IS_COMPRESSED`, include i 2 byte di `originalSize` anteposti ai dati compressi
  (`[A]` 279-286, 323-332, 357-372). Non è la lunghezza del testo.
- [ ] **H4** Flag ammessi in v1 (`[A]` 222-227):
  `0x01 HAS_RECIPIENT`, `0x02 HAS_SIGNATURE`, `0x04 IS_COMPRESSED`.
  `0x08 HAS_ROUTE` è **solo v2**: in v1 il decoder lo ignora (`[A]` 447-448) e
  l'encoder non deve mai emetterlo. `0x10` è il flag RSR di iOS, non presente su
  Android: non usarlo.
- [ ] **H5** Un MESSAGE broadcast firmato ha flags `0x03` (recipient + signature).
  Un ANNOUNCE broadcast firmato ha flags `0x02` (niente recipient: `recipientID`
  assente, non 8×FF — `[M]` 832-837).
- [ ] **H6** `senderID` è esattamente 8 byte, nessun padding applicativo oltre
  l'eventuale zero-pad a 8 (`[A]` 334-337). Deve essere il peer ID derivato dalla
  chiave Noise (§4).
- [ ] **H7** `ttl = 7` (`MESSAGE_TTL_HOPS`) su announce e message; il TTL **non**
  entra nella firma (§3). In ricezione accettare 0..255 ma non usarlo come prova
  di autenticità: chiunque può riscrivere il TTL senza invalidare la firma.
- [ ] **H8** Nessuna API del componente deve produrre frame > 512 byte: sopra
  quella soglia l'app ufficiale frammenta (`AppConstants.Fragmentation.
  FRAGMENT_SIZE_THRESHOLD = 512`) e il componente non riassembla `0x20`.
  `kMaxPacket = 2048` è un limite di sicurezza, non una taglia di trasmissione.

---

## 2. Padding — **due regole diverse, non una**

> Il README del componente dice "padding PKCS#7 a 256/512/1024/2048" per il frame.
> È impreciso e induce in errore: quelle soglie valgono **solo per la preimage di
> firma**. Sul filo i frame pubblici (announce/message) viaggiano **senza padding**
> (`[B]` 14-31, `[T]` 11-17, test `[T]` 47-79). Correggere il README.

### 2a. Padding della preimage di firma (regola vecchia, obbligatoria)

- [ ] **P1** `n` = dimensione del frame **senza firma e senza padding**
  (header + senderID + recipientID + payload). Non è la dimensione del payload.
- [ ] **P2** `target` = il primo di `256, 512, 1024, 2048` con `n + 16 <= target`;
  se nessuno basta, `target = n` (`[P]` 94-100; `[K]` 131-135;
  `[A]` 140-156 + `MessagePadding.kt` 16-30).
- [ ] **P3** `pad = target - n`. Si applica **solo se `0 < pad <= 255`**: `pad`
  byte tutti uguali a `pad` (`[P]` 25-38; `[A]` 288-294). Se `pad > 255` la
  preimage resta **non padded**. Questa è la trappola principale: non è un
  PKCS#7 "padda sempre", e non si aggiunge un blocco intero.
- [ ] **P4** Tabella dei confini (`n` = frame non firmato). I valori tra parentesi
  sono verificati dai test ufficiali `SigningPreimageTests.swift` (stesso
  repo/commit di `[K]`) e da `[W]` `padding.signingBlockSizes`:

  | `n` | target | pad | applicato |
  |-----|--------|-----|-----------|
  | 1..240 | 256 | 255..16 | sì |
  | 241..256 | — | 271..256 | **no** |
  | 257..496 | 512 | 255..16 | sì |
  | 497..768 | — | 527..256 | **no** |
  | 769..1008 | 1024 | 255..16 | sì |
  | 1009..1792 | — | 1039..256 | **no** |
  | 1793..2032 | 2048 | 255..16 | sì |
  | ≥ 2033 | — | — | **no** |

  Casi campione ufficiali: `200→256`, `240→256`, `241→241`, `255→255`,
  `256→256`, `300→512`, `497→497`, `600→600`, `768→768`, `900→1024`,
  `1009→1009`, `1800→2048`, `2040→2040` (`[W]` righe 172-233).
- [ ] **P5** `n = 600` **non** produce 1024: 600+16=616 ≤1024, pad=424 >255 →
  preimage di 600 byte. Se il codice produce 1024, la firma è invalida per
  l'app. Test obbligatorio.

### 2b. Padding del frame sul filo

- [ ] **P6** Regola wire attuale (iOS): stride di 256 —
  `256, 512, 768, 1024, 1280, 1536, 1792, 2048` — con `pad = target - n`,
  applicato se `1..255`, **nessun padding** se `n` è multiplo di 256 o > 2048
  (`[P]` 19-22, 77-90). Non è la lista `{256,512,1024,2048}`. Android nel codec
  generico usa ancora la lista vecchia (`MessagePadding.kt` 11), ma sul filo BLE
  la applica solo ai frame Noise: per announce/message vale P7.
- [ ] **P7** Solo i frame Noise (`0x10`, `0x11`) sono paddati sul filo; announce,
  message, leave, fragment, file transfer **no** (`[B]` 14-31; `[T]` 11-17;
  test `[T]` 47-107). Quindi un announce da 161 byte esce da 161 byte, non 256.
- [ ] **P8** Il padding del filo **non è coperto dalla firma e non è integrità**:
  il decoder ufficiale ignora i byte in coda (`[A]` 487 usa `<`, non `==`;
  `[A]` 408-416). Non usare il padding per validare nulla.
- [ ] **P9** Decodifica tollerante: prova prima il frame così com'è, poi
  eventualmente `unpad` (PKCS#7 stretto: ultimo byte `N` in `1..len`, tutti gli
  ultimi `N` byte uguali a `N`) (`[A]` 404-416; `[P]` 49-74). Un frame non
  paddato che termina con un byte "che sembra padding" deve comunque decodificare.
- [ ] **P10** Round-trip: encode → decode deve restituire gli stessi campi per
  `n` ai confini 240/241/256/257/496/497/768/769/1008/1009/1792/1793/2032/2033.

---

## 3. Preimage di firma Ed25519

- [ ] **F1** Ricetta byte-exact:
  1. serializzare il header con **`ttl = 0`**;
  2. nei flags azzerare `HAS_SIGNATURE (0x02)` e `RSR (0x10)`; lasciare
     `HAS_RECIPIENT` e `IS_COMPRESSED` come sul filo;
  3. appendere `senderID`, `recipientID` (se presente), **payload identico a
     quello sul filo** (se compresso: byte compressi + prefisso `originalSize`);
  4. **non** appendere la firma e **non** appendere il padding del filo;
  5. applicare la regola §2a alla preimage risultante.
  Fonti: `[K]` 129-165 (iOS), `[A]` 136-156 (Android, `SYNC_TTL_HOPS = 0`,
  `AppConstants.kt` 11), `[P]` 92-100.
- [ ] **F2** `ttl` sul filo resta 7; solo la copia usata per firmare/verificare ha
  TTL 0. Se il codice firma con TTL 7, l'app rifiuta.
- [ ] **F3** La firma non copre: TTL, bit `HAS_SIGNATURE`, bit `RSR`, padding del
  filo. Tutto il resto sì: version, type, timestamp, flags residui, sender,
  recipient, payload e `payloadLength`.
- [ ] **F4** La firma va calcolata sulla **preimage ricostruita**, non sul frame
  ricevuto: in ricezione si decodifica, si ri-serializza con TTL 0 e senza firma,
  si ri-applica il padding §2a, poi si verifica.
- [ ] **F5** Se `IS_COMPRESSED`, la preimage usa i byte compressi **originali**.
  Non decomprimere e ricomprimere: il deflate non è canonico tra Android e iOS
  (`[A]` 47-66, 252-268). Verificare prima (payload grezzo), decomprimere dopo
  solo per il testo.
- [ ] **F6** Non comprimere in uscita: i messaggi pubblici stanno in 220 byte e
  l'app non richiede compressione. `IS_COMPRESSED = 0` è sempre accettato; evita
  la classe di bug F5 in trasmissione.
- [ ] **F7** Firma = 64 byte Ed25519 pura (RFC 8032), chiave = `signPub[32]`
  annunciata nel TLV `0x03`. TweetNaCl `crypto_sign_detached` produce gli stessi
  byte di Node/OpenSSL (vedi vettore V1).
- [ ] **F8** Dopo la firma si setta `HAS_SIGNATURE` nel frame e si appendono i 64
  byte: la firma non include sé stessa, quindi il flag si setta **dopo**.

---

## 4. ANNOUNCE (type `0x01`)

- [ ] **A1** Payload = TLVs concatenati `type(1) | len(1) | value(len)`, in
  quest'ordine nell'encoder ufficiale (`[S]` 33-53; `[I]` 49-62):

  | Tipo | Campo | Len | Note |
  |------|-------|-----|------|
  | `0x01` | nickname | 0..255 | UTF-8; vuoto tecnicamente decodificabile, UI ufficiale max 15 caratteri |
  | `0x02` | Noise static pub | **32** | X25519 (`Curve25519.KeyAgreement`) |
  | `0x03` | Ed25519 signing pub | **32** | obbligatoria |
  | `0x04` | directNeighbors | N×8 | opzionale, max 10 ID (iOS) |
  | `0x05` | capabilities | 1..255 | opzionale, LE minimale |
  | `0x06` | bridgeGeohash | ≤12 | opzionale |

  Per `#bluetooth` bastano `0x01+0x02+0x03`.
- [ ] **A2** I tre TLV sono tutti obbligatori: se manca uno, l'announce è
  scartato (`[S]` 129; `[I]` 136-141; `[V]` 23).
- [ ] **A3** `0x02` e `0x03` devono essere esattamente 32 byte: la derivazione
  del peer ID e la verifica falliscono altrimenti (`[N]` 19-24; `[V]` 24-27).
- [ ] **A4** `peerID = SHA256(noisePub[32])[0..7]` (primi **8 byte**), in hex
  minuscolo sono i 16 caratteri usati dall'app (`[N]` 6-24). Il valore atteso
  per la chiave dei vettori è `00e988677eecf94c` (`[W]` `peerID.shortPeerID`).
- [ ] **A5** Binding: `packet.senderID` **e** il peer ID annunciato via BLE
  devono entrambi coincidere con `SHA256(noisePub)[0..7]`, altrimenti l'app
  rifiuta (`[V]` 26-27). Jonni: l'advertising deve portare lo stesso ID.
- [ ] **A6** La firma è obbligatoria: `packet.signature == null` → rifiuto
  (`[V]` 29-30; `[J]` 31-37, 276-316). Non copiare `[E]` 524-528, che accetta
  announce non firmati.
- [ ] **A7** La chiave Ed25519 usata per verificare è quella **dentro il payload**
  TLV `0x03`, non una chiave nota a priori. La fiducia nasce dal binding
  peerID↔noise key più l'auto-firma; l'app poi pinna la signing key e rifiuta
  cambi (`[J]` 301-315; `[X]` 332-341).
- [ ] **A8** Persistenza: `noisePriv` e `signPriv` in NVS, generati una sola
  volta. Se cambiano a ogni boot, l'app rifiuta il nuovo announce mentre ha
  ancora il peer vecchio in cache (A7). `[E]` 97-122 è il modello corretto.
- [ ] **A9** TLV sconosciuti: ignorati in lettura (`[S]` 101; `[I]` 128-132);
  TLV malformato (len oltre il buffer) → announce scartato (`[S]` 98-99;
  `[I]` 108).
- [ ] **A10** Un byte residuo finale è tollerato da entrambi i decoder
  (`allowTrailingHeaderRemainder: true`, `[S]` 95; `[I]` 97), ma l'encoder deve
  emettere TLVs esatti senza residui.
- [ ] **A11** Duplicati: i client ufficiali usano l'ultimo (last wins). Il
  componente può rifiutarli per prudenza, ma solo se non rifiuta announce
  legittimi (che non ne contengono).
- [ ] **A12** Nickname: `nickname[16]` è 16 **byte**, non 16 caratteri. Troncare
  su confine di codepoint UTF-8 e mai emettere UTF-8 invalido; sanitizzare i
  caratteri di controllo in ricezione (`[E]` 268-278 è un buon modello).

---

## 5. MESSAGE broadcast (type `0x02`)

- [ ] **M1** `recipientID = 8×0xFF` (`SpecialRecipients.BROADCAST`, `[A]` 43-45),
  come fa il sender ufficiale (`[M]` 531-540). Il decoder accetta anche
  `recipientID == null`, ma l'emissione deve usare 8×FF (`[X]` 429-433).
- [ ] **M2** Payload = **UTF-8 grezzo**, nessun TLV, nessun length prefix,
  nessun NUL terminatore (`[M]` 537; `[X]` 499-506). Non è JSON e non è il
  `PrivateMessagePacket` di `[S]` 218-271.
- [ ] **M3** Firma obbligatoria: `MESSAGE` è nei `SIGNED_MESSAGE_TYPES`
  (`[J]` 31-37); senza firma o senza chiave nota → scarto (`[J]` 319-334).
  Firma sulla preimage §3.
- [ ] **M4** Ordine di protocollo: l'app mostra messaggi pubblici solo di peer
  `isVerifiedNickname`, cioè dopo un announce valido (`[X]` 469-474, 354-361).
  Quindi: announce accettato **prima** del primo message; un message inviato
  subito dopo la connessione può essere scartato.
- [ ] **M5** Testo: max 220 byte (`kMaxText`), nessun byte di controllo, nessun
  troncamento a metà codepoint. `buildMessage(const char*)` deve fermarsi a 220
  byte e non leggere oltre il NUL.
- [ ] **M6** `ttl = 7`. Nessun framing aggiuntivo: il frame è esattamente
  §1 con `payloadLength = strlen(utf8)`.
- [ ] **M7** Dedup app: chiave `(peerID, hash(type+sender+timestamp+payload))`,
  finestra 5 minuti (`[J]` 57-115, 257-259). Il componente deve avere un
  proprio seen-set bounded (≥10 min, max N entry) per non ripubblicare/rimostrare
  lo stesso messaggio.
- [ ] **M8** Un MESSAGE non ha un controllo di freschezza esplicito su Android:
  oltre la finestra di dedup un replay firmato tornerebbe visibile. Il
  componente deve scartare `timestamp` più vecchi di 10 minuti (e nel futuro di
  10 minuti) **nel proprio** path, senza assumere che lo faccia l'app.

---

## 6. Clock: perché la Cardputer "sparita" e come entra

- [ ] **C1** L'app rifiuta un ANNOUNCE se `abs(now - packet.timestamp) >
  10 minuti` (`[V]` 11, 20-22; `[X]` 31, 286-291). Con clock a 0 o al boot
  (`esp_timer`), ogni announce viene scartato: la Cardputer non compare.
- [ ] **C2** `LEAVE` ha una finestra più stretta, 5 minuti (`[J]` 73-83). Non
  usare LEAVE per il discovery.
- [ ] **C3** Bootstrap obbligatorio, in quest'ordine:
  1. ascoltare senza trasmettere;
  2. al primo **ANNOUNCE valido** (TLV + binding peerID + firma Ed25519, §4),
     leggere `packet.timestamp` e fissare `offset = peerTs - uptimeMs`;
  3. da quel momento `nowMs() = uptimeMs + offset`;
  4. solo allora inviare il proprio ANNOUNCE;
  5. inviare MESSAGE solo dopo che l'announce è partito.
- [ ] **C4** Non sincronizzare da un pacchetto non autenticato: un MESSAGE da peer
  sconosciuto (o un announce con firma invalida) non deve muovere il clock, o si
  finisce per annunciare con un orario arbitrario e farsi rifiutare.
- [ ] **C5** `syncClockFromPeer` deve essere **monotono**: non spostare il clock
  all'indietro; accettare un nuovo valore solo se `peerTs > nowMs()` (o se è il
  primo sync). Il README dice "primo pacchetto": restringere a "primo announce
  verificato" e documentarlo.
- [ ] **C6** Sanity bounds sul timestamp accettato: `[1577836800000,
  4102444800000]` (2020-01-01 .. 2100-01-01), come `[E]` 35-36. Fuori range →
  non sincronizzare.
- [ ] **C7** Se non arriva nessun announce entro N secondi, **non** trasmettere:
  un frame con timestamp 0 viene rifiutato e sporca solo l'aria.
- [ ] **C8** Dopo il sync, riallineare periodicamente (es. ogni announce ricevuto
  con timestamp maggiore) per compensare il drift di `esp_timer`; non usare
  `time(nullptr)` senza SNTP.
- [ ] **C9** Test: con clock a 0 il componente non deve emettere nulla; dopo un
  announce sintetico a `T`, `nowMs()` deve cadere in `[T, T+1s]`.

---

## 7. Casi ostili (input non fidato)

| ID | Caso | Comportamento richiesto | Fonte |
|----|------|--------------------------|-------|
| O1 | frame < 22 byte | rifiuto immediato, nessuna lettura | `[A]` 426; `[E]` 125 |
| O2 | `payloadLength` > byte rimanenti | rifiuto **prima** di allocare; mai `malloc(payloadLength)` | `[A]` 457-487 |
| O3 | `payloadLength = 0xFFFF` su frame corto | rifiuto (O2) | `[A]` 467-487 |
| O4 | `HAS_RECIPIENT` ma mancano 8 byte | rifiuto (`expectedSize`) | `[A]` 467-487 |
| O5 | `HAS_SIGNATURE` ma mancano 64 byte | rifiuto | `[A]` 485-487, 580-584 |
| O6 | versione ≠ 1/2 | rifiuto | `[A]` 431-432 |
| O7 | type sconosciuto | ignorare, non mostrare, non rilanciare | `[A]` 13-37 |
| O8 | padding corrotto (ultimo byte 0, N > len, byte diversi) | **non** è un errore fatale: trattare come non paddato e decodificare; non troncare un frame valido | `[P]` 49-74; `[A]` 408-416 |
| O9 | firma invalida | scarto; non aggiornare nickname/peer cache | `[V]` 29-35 |
| O10 | `senderID` ≠ `SHA256(noisePub)[0..7]` | scarto | `[V]` 26-27 |
| O11 | peer ID advertised ≠ derivato | scarto (binding A5) | `[V]` 27 |
| O12 | replay ANNOUNCE | ammesso solo se `ttl >= 7` (announce fresco); altrimenti dedup | `[J]` 89-99 |
| O13 | replay MESSAGE | dedup 5 min; oltre, scartare per timestamp (M8) | `[J]` 57-115 |
| O14 | TLV con len oltre il buffer | scarto dell'announce | `[I]` 108; `[S]` 98-99 |
| O15 | TLV mancante (01/02/03) | scarto | `[I]` 136-141 |
| O16 | chiave 0x02/0x03 di lunghezza ≠ 32 | scarto | `[N]` 19-24; `[V]` 24 |
| O17 | announce non firmato | scarto (non copiare `[E]`) | `[V]` 29 |
| O18 | `IS_COMPRESSED` con `originalSize = 0` o > cap | scarto | `[A]` 529-535 |
| O19 | compression bomb (`originalSize > compressed*ratio`) | scarto | `[A]` 543-547 |
| O20 | byte in coda dopo la firma | tollerati dal decoder ufficiale, ma **esclusi** dalla preimage; non usarli | `[A]` 487; §2b P8 |
| O21 | TTL manomesso | firma resta valida by design: non usare il TTL come autenticazione, solo come hop budget | §3 F3 |
| O22 | timestamp futuro/passato | announce: scarto oltre ±10 min; message: scarto oltre ±10 min | `[V]` 20-22 |
| O23 | nickname non-UTF8 / con control char | sostituire/sanitizzare, mai passare al display così com'è | `[E]` 268-278 |
| O24 | payload MESSAGE vuoto | scartare lato UI (l'app mostrerebbe stringa vuota) | `[X]` 499-506 |
| O25 | frame dal proprio peer ID | ignorare (loop) | `[E]` 500-503 |
| O26 | frame > 512 byte / fragment `0x20` | non riassemblare in v1: scartare con log, non bloccare il resto | §1 H8 |

Note su `[E]` da **non** copiare: E1 accetta announce senza firma (O17);
E2 non applica alcun clock skew in ricezione (C1); E3 richiede `offset == length`
sui TLV, più severo dei client ufficiali (A10) — va bene come scelta, ma non è
"compatibilità".

---

## 8. Vettori di test minimi

Tutti i valori sono riproducibili: chiavi e timestamp vengono da `[W]`
(`inputs.signingSeed = 42…42`, `signingPublicKey = 2152…db12`,
`noisePublicKey = a0a1…bf`, `timestampMillis = 1764460800000`), la firma è
Ed25519 standard sulla preimage §3. Verificare con TweetNaCl e con una seconda
implementazione (Node/OpenSSL) che i byte coincidano.

> Il timestamp `1764460800000` è del 2025-11-30: questi vettori servono per i
> test byte-level, **non** per un announce live (l'app lo rifiuterebbe per
> skew). Per la prova su telefono rigenerare la firma con `nowMs()` corrente.

### V1 — ANNOUNCE completo (161 byte)

Input: nickname `alice`, noise `a0a1…bf`, signing pub `2152…db12`,
peerID `00e988677eecf94c`, TTL 7, timestamp `1764460800000`.

Payload TLV (75 byte):
```
0105616c6963650220a0a1a2a3a4a5a6a7a8a9aaabacadaeafb0b1b2b3b4b5b6b7b8b9babbbcbdbebf
03202152f8d19b791d24453242e15f2eab6cb7cffa7b6a5ed30097960e069881db12
```

Frame non firmato (97 byte, flags `0x00`, TTL 7):
```
0101070000019ad20f280000004b00e988677eecf94c0105616c6963650220a0a1a2a3a4a5a6a7a8a9
aaabacadaeafb0b1b2b3b4b5b6b7b8b9babbbcbdbebf03202152f8d19b791d24453242e15f2eab6cb7
cffa7b6a5ed30097960e069881db12
```

Preimage (256 byte; TTL=0, flags `0x00`, 159 byte `0x9f`):
```
0101000000019ad20f280000004b00e988677eecf94c0105616c6963650220a0a1a2a3a4a5a6a7a8a9aaabacadaeafb0
b1b2b3b4b5b6b7b8b9babbbcbdbebf03202152f8d19b791d24453242e15f2eab6cb7cffa7b6a5ed30097960e069881db
129f9f9f9f9f9f9f9f9f9f9f9f9f9f9f9f9f9f9f9f9f9f9f9f9f9f9f9f9f9f9f9f9f9f9f9f9f9f9f9f9f9f9f9f9f9f9f
9f9f9f9f9f9f9f9f9f9f9f9f9f9f9f9f9f9f9f9f9f9f9f9f9f9f9f9f9f9f9f9f9f9f9f9f9f9f9f9f9f9f9f9f9f9f9f9f
9f9f9f9f9f9f9f9f9f9f9f9f9f9f9f9f9f9f9f9f9f9f9f9f9f9f9f9f9f9f9f9f9f9f9f9f9f9f9f9f9f9f9f9f9f9f9f9f
9f9f9f9f9f9f9f9f9f9f9f9f9f9f9f9f
```

Firma (64 byte):
```
526bb9ab678b8822e62a9cad7db6f3fb290b9dc250bec23544ba82de13dfdbfd
97aea90cf9b2bcbb4d594684162192cf798b7168e06e0a17febec94a51ffcd02
```

Frame finale (161 byte, flags `0x02`):
```
0101070000019ad20f280002004b00e988677eecf94c0105616c6963650220a0a1a2a3a4a5a6a7a8a9
aaabacadaeafb0b1b2b3b4b5b6b7b8b9babbbcbdbebf03202152f8d19b791d24453242e15f2eab6cb7
cffa7b6a5ed30097960e069881db12526bb9ab678b8822e62a9cad7db6f3fb290b9dc250bec23544ba
82de13dfdbfd97aea90cf9b2bcbb4d594684162192cf798b7168e06e0a17febec94a51ffcd02
```

### V2 — MESSAGE broadcast 8×FF (104 byte)

Input: sender `1122334455667788`, payload `hello mesh`, recipient `FF×8`,
TTL 7, timestamp `1764460800000`. Preimage 256 byte (pad `0xd8` ×216).

Frame finale:
```
0102070000019ad20f280003000a1122334455667788ffffffffffffffff68656c6c6f206d657368
0155659463cb8fe192332b070bb956a1b303e2f8bf2d20e2304cfca848d2bd3b
c5d7ded6331007edd835b2cae1bbc11adb8f93f6551072e1a4e2006c704fc708
```

### V3 — Decodifica di un frame ufficiale (`[W]` `binaryProtocol.frames[0]`)

Frame non firmato, 32 byte, da paddare a 256 con `0xe0` per il test del padding
del filo:
```
0102070000019ad20f280000000a112233445566778868656c6c6f206d657368
```
Deve decodificare in `type=2`, `senderID=1122334455667788`,
`payload="hello mesh"`, `ttl=7`. Solo test di decodifica: un MESSAGE reale è
firmato e senza firma l'app lo scarta (M3).

### V4 — Test negativi obbligatori

- [ ] **T1** V1: `verify(signature, preimage) == true` con la pub `2152…db12`.
- [ ] **T2** Cambiare un bit della preimage → `false`.
- [ ] **T3** Firmare con TTL 7 invece di 0 → l'app rifiuta. Asserire `false`
  contro la preimage ufficiale.
- [ ] **T4** Cambiare `timestamp` di 1 ms → `false` (il timestamp è firmato).
- [ ] **T5** Frame V1 con flags `0x06` (signature+compressed) ma payload non
  compresso → decode fallisce o firma fallisce; mai accettato.
- [ ] **T6** `n = 600`: preimage 600 byte, nessun padding (§2a P5).
- [ ] **T7** `n = 241, 256, 497, 768, 1009, 1792` → nessun padding.
- [ ] **T8** `n = 240, 257, 900, 1793, 2032` → padding applicato con il byte
  corretto.
- [ ] **T9** Decode(V1) → encode(senza padding) → i byte coincidono con il frame
  V1 meno la firma.
- [ ] **T10** `parseIncoming` su V1 restituisce `isAnnounce=true`,
  `senderId=00e988677eecf94c`, `nickname="alice"`, `hasText=false`.
- [ ] **T11** `parseIncoming` su V2 restituisce `hasText=true`,
  `text="hello mesh"`, `senderId=1122334455667788`, `senderNoisePub` vuota.
- [ ] **T12** `parseIncoming` su frame troncato a 21 byte, 22 byte, 30 byte,
  160 byte → `false`, nessun crash, nessuna allocazione > input.
- [ ] **T13** Doppio parse dello stesso frame → il seen-set lo scarta la seconda
  volta (o lo marca duplicato).
- [ ] **T14** Con `nowMs() == 0`, `buildAnnounce` restituisce `false` (C7).

### V5 — Prova live (con telefono)

- [ ] **L1** Cattura BLE del frame di announce: deve essere di 161 byte con le
  chiavi di test, o comunque coerente con §1/§3 con le chiavi reali.
- [ ] **L2** L'app mostra `ORBIT` nella lista peer entro ~10 s.
- [ ] **L3** Un messaggio `hello` compare su `#bluetooth`.
- [ ] **L4** Un messaggio dell'app compare sulla Cardputer (se <100 byte).
- [ ] **L5** Riavviare la Cardputer: stesso peer ID e stesso nickname, nessun
  "peer nuovo" duplicato sull'app (A8).

---

## 9. Punti aperti / rischi nell'interfaccia attuale

Da risolvere **prima** del merge; non sono preferenze di stile.

- [ ] **R1 — Compressione assente (bloccante).** `kMaxText = 220` ma l'app
  comprime i payload ≥100 byte con rapporto <0.9 (`[C]` 21-50). Testo normale
  (>100 byte) arriva con `IS_COMPRESSED` e senza un inflate il componente non
  mostra nulla. `BitchatProtocol.h` non espone né `inflate` né un flag
  "compressed". Decisione: includere miniz/zlib (come `[E]` 326-333) o
  dichiarare esplicitamente il limite 99 byte. Oggi il README promette 220.
- [ ] **R2 — Formato di `signPriv[64]` ambiguo (bloccante).** Il commento dice
  "Ed25519 secret key (TweetNaCl format)": in TweetNaCl `crypto_sign_keypair`
  produce `sk = seed(32) || pk(32)`. Se `identityEnsure` mette solo il seed nei
  primi 32 byte e lascia il resto a zero, `crypto_sign_detached` firma con una
  chiave diversa da quella annunciata → l'app rifiuta tutto. Va specificato e
  testato con V1.
- [ ] **R3 — `syncClockFromPeer(uint64_t)` non specifica assoluto vs offset.**
  Il commento in `BitchatProtocol.h` 44-47 dice "offset", la firma sembra un
  timestamp assoluto. Inoltre non è chiaro se `parseIncoming` la chiama da solo.
  Definire: memorizza `offset = peerTs - esp_timer_ms`, monotono (C5), chiamata
  solo su announce verificato (C4).
- [ ] **R4 — Nessun evento di connessione/subscribe nel transport.**
  `BitchatTransport.h` espone solo `transportPeerCount/HasSubscriber`; senza un
  hook 0→1 non si sa quando (ri)annunciare. Con l'app che richiede un announce
  per peer, serve un announce periodico (5–10 s) o un poll del contatore.
- [ ] **R5 — `parseIncoming` non distingue "verificato" da "solo parsato".**
  `Incoming` non ha `isVerified`; se una firma invalida produce `hasText=false`
  va bene, ma va garantito che **non** aggiorni `peerNickname` né il clock.
  Meglio un campo esplicito o un enum di esito.
- [ ] **R6 — `senderNoisePub` in `Incoming` è valorizzato solo per gli
  announce.** Per un MESSAGE è zeri: documentarlo o toglierlo, altrimenti il
  chiamante può credere che sia la chiave del mittente.
- [ ] **R7 — `identityLoad/Ensure` devono persistere entrambe le chiavi.**
  Rigenerare `signPriv` invalida il pin dell'app (A8). Serve un test di
  riavvio, non solo un round-trip in RAM.
- [ ] **R8 — MTU non negoziato/garantito.** Un frame da 161 byte richiede
  ATT MTU ≥ 164; con MTU 23 la write viene troncata silenziosamente. NimBLE
  deve chiedere MTU ≥ 256 e `transportSend` deve rifiutare `len > mtu-3`.
- [ ] **R9 — `buildAnnounce/buildMessage` non prendono `now`/`ttl`.** Rende i
  test non deterministici e non permette di iniettare un clock finto. Passare
  `nowMs` e `ttl` come parametri (o un seam di test) senza cambiare la
  semantica pubblica.
- [ ] **R10 — README errato sul padding.** Riga 32: "padding PKCS#7 a
  256/512/1024/2048" descrive la preimage, non il filo; riga 40-41 è corretta
  ma omette che il padding della preimage è condizionale (0..255). Aggiornare
  dopo aver chiuso §2.
- [ ] **R11 — `kMaxPacket = 2048` non copre i fragment.** Un messaggio pubblico
  lungo arriva come `0x20` e viene scartato: è un limite accettabile per
  `#bluetooth`, ma va scritto nel README e loggato, non lasciato silenzioso.
- [ ] **R12 — TLV `0x05 capabilities` assente.** L'app lo invia ma non lo
  richiede; se in futuro una feature viene gated su un bit, l'assenza è un
  problema. Per ora: ometterlo è corretto, ma va deciso e documentato.

### Domande bloccanti per Micael/Jonni

1. `signPriv` è `seed||pub` (64 byte TweetNaCl) o solo seed? (R2)
2. DEFLATE in scope sì/no? Se no, il limite reale è 99 byte, non 220. (R1)
3. `parseIncoming` verifica la firma dei MESSAGE con la chiave pinnata
   dall'announce? (M3/M4)
4. Il frame in uscita è **non paddato** per announce/message? (P7)
5. Il clock si sincronizza solo da un announce verificato, ed è monotono? (C4/C5)
6. Il transport chiede MTU ≥ 256 e riannuncia al subscribe? (R4/R8)
