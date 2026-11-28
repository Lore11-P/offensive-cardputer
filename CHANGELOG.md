# Changelog

Tutte le modifiche rilevanti del progetto. Formato basato su Keep a Changelog.

## [3.0.0] - 2026-11-28

> **Nota: minor changes.** Versione applicativa sempre **3.0.0**; questa voce
> raccoglie i fix incrementali del firmware ESP-IDF senza cambio di versione.

### Corretto

- **SSID/beacon spam**: template beacon 2.x completo (109 byte, RSN/WPA2,
  rates e DS), modalità promiscua e hop canali 1-11 ogni 8 frame.
- **Nomi musica su SD**: abilitati FATFS LFN e UTF-8; album e brani non
  mostrano più gli alias 8.3 (`THEDAR~1`).
- **Giochi Wren**: framebuffer 16bpp creato una volta e mai rilasciato,
  landscape automatico, gate 116 KB, stack task 20 KB, audio/netif liberati
  prima della VM. 2048/breakout/flappy verificati anche con 50 KB di heap
  occupati.
- **Giochi nativi**: rotazione scelta con `width > height`, ripristino della
  rotazione utente all'uscita.
- **Deauth**: patch post-build per il filtro IDF 5.4 (`patch_raw_tx.py`),
  verificata con `deauth-tx=OK`.
- **Store**: `downloadGame()` riconnette il WiFi spento dal runtime Wren.
- **Boot**: framebuffer allocato direttamente nella rotazione salvata.

### Aggiunto

- Firmware ESP-IDF 3.0 con Musica, BLE, WiFi/offensive, IR, Strumenti,
  Store, giochi, Chat, Zorbo e test seriale.
- Documentazione: `docs/3.0-STATO.md`, `docs/TEST-3.0-SERIALE.md`,
  `docs/AVVISO-LEGALE.md`, `COSA-NON-FATTO.md`.

## [2.3.4] - 2026-11-25

### Corretto

- **Giochi Wren: reboot per memoria esaurita**. Misure sul device (log seriale, gioco 2048 da 5.457 B sul percorso reale Store, con catalogo e voci di menu vivi): la VM costa 77,7 KB fissi e compilazione+esecuzione altri ~37 KB, mentre dopo aver liberato framebuffer e BLE restavano ~112 KB con uno stack da 48 KB. Wren non ha un percorso di errore per l'OOM (una `realloc` a NULL diventa un fault), quindi il superamento della soglia era un reboot. Ora:
  - stack del task `wren-game` da 48 KB a 32 KB (misurato: 11,7 KB usati, high-water mark registrato in `diag::log`);
  - `MAX_LOCALS`/`MAX_UPVALUES` di Wren da 256 a 64: la `struct Compiler` passa da ~6,4 KB a ~1,5 KB per livello di annidamento (funzione/metodo/blocco), che era il vero consumo di stack;
  - il decoder audio (~40 KB, mai liberato prima) viene distrutto da `audioout::releaseDecoder()` all'avvio del gioco: chi ascoltava Radio/Musica non perde piu' la memoria;
  - semafori e task vengono creati **prima** di liberare il framebuffer, cosi' il suo blocco da 64 KB non viene spezzato da allocazioni piccole;
  - gate a 136 KB liberi + 24 KB contigui, con messaggio "Memoria insufficiente" al posto del reboot.
  Risultato misurato: tutti e 5 i giochi dello Store partono e girano con ~20-45 KB di heap libero (prima: 8 KB, sotto la soglia di fault).
- **Log seriale**: env `cardputer-adv-serlog` (firmware di produzione + `diag::log` su USB CDC) e `cardputer-adv-probe` (all'avvio connette il WiFi, scarica il catalogo e lancia da solo i giochi su SD, senza input). `tools/serial_log.py` cattura COM5 con timestamp e riapre la porta dopo la ri-enumerazione USB.
- **Flicker e "Memoria insufficiente" al secondo gioco**: il ripiego del framebuffer a 8 bpp su heap normale allocava i 32,4 KB ma non impostava `s_spriteOk`. Effetto: `releaseFramebuffer()` usciva subito e non liberava il buffer, quindi dal secondo gioco lo heap restava a ~111 KB (< gate 136 KB) e lo sprite non veniva nemmeno usato per disegnare. Ora il ripiego e' un framebuffer a tutti gli effetti (double buffer RGB332, niente flicker) e viene liberato/riallocato a ogni partita. Misurato sul device: 5 giochi di fila, gate sempre 139 KB, `restore=1`, `8 bpp su heap normale`.
- **Giochi nativi "caldi"**: flag `ENABLE_HOT_GAMES` (attivo in `cardputer-adv` e probe) compila sempre i 5 titoli presenti anche nello Store (2048, Breakout, Flappy, Pong, Snake): +23,8 KB di flash, 0 B di bss. In **Giochi** restano disponibili anche senza Wren; l'arcade completo resta dietro `ENABLE_MODULE_GAMES`.
- **Console diagnostica seriale** (`ORBIT_DIAG_CONSOLE`, attiva in `serlog`/`probe`/`diag`): `heap`, `fb [rel|res]`, `games`, `run <nome>`, `tasks`, `wifi`, `reset`. Il task console viene sospeso durante i giochi per non consumare heap. Client: `tools/serial_diag.py --cmd heap --cmd "run 2048"`. La scheda si riavvia con `esptool --after watchdog-reset` (il reset RTS la lascia in download mode).

### Noto

- Dopo un gioco il framebuffer viene riallocato a 8 bpp (RGB332): la UI resta fluida ma con 256 colori invece di 65.536. E' il compromesso che evita il disegno diretto quando 64,8 KB contigui non sono disponibili.

## [2.3.3] - 2026-11-24

### Corretto

- **Giochi Wren**: il framebuffer full-screen (65 KB) e il BLE (se inizializzato) vengono liberati prima della VM e ripristinati all'uscita; stack del task portato a 32 KB (misurato: `wrenNewVM` ne usa ~19,8 KB e un gioco con blocchi ~26 KB); `heapGrowthPercent=20` riduce il picco; gate heap a 190 KB + blocco contiguo >=64 KB; limite gioco a 8 KB; uscita senza allocazioni (`g_exitRequested`). Questo copre il picco reale di 2048 (~130 KB) senza OOM.

## [2.3.2] - 2026-11-24

### Corretto

- **Riavvio all'apertura dei giochi Wren**: il runtime ora gira in un task dedicato con 24 KB di stack, separato dal loop task da 16 KB; il compilatore Wren e' ricorsivo e poteva esaurire lo stack della UI. Il task viene distrutto a fine partita. Restano attivi il WiFi spento prima del gioco, la riserva esatta del codice e il limite heap della 2.3.1.

## [2.3.1] - 2026-11-24

### Corretto

- **Riavvio all'apertura di un gioco**: la VM Wren partiva con 32 KB di heap e il codice veniva riservato per 32 KB anche per giochi da 5 KB, con il WiFi dello Store ancora acceso. Ora il WiFi viene spento prima del gioco, la riserva e' esattamente la dimensione del file, l'heap iniziale Wren e' 16 KB e c'e' un controllo di heap minimo con messaggio invece del crash.
- **USB**: il buffer da 8 KB non e' piu' statico ma allocato solo durante il trasferimento, restituendo 8 KB di RAM al resto del firmware.
- **Store**: il download riconnette il WiFi se un gioco precedente lo ha spento.

## [2.3.0] - 2026-11-24

### Aggiunto

- **USB file transfer**: dal menu Sistema > USB file il device riceve file dal PC via USB CDC. `tools/usb_put.py COM5 file [path]` invia un header con path, dimensione e CRC-32, poi chunk da 8 KB con ACK; il device scrive su microSD in `/percorso/file.part`, verifica il CRC e rinomina il file solo alla fine. Timeout 15 s per l'header e 10 s per chunk, `ESC` per uscire.
- **Store**: aggiunti **2048** e **Flappy** al catalogo firmato (5 giochi totali); catalogo e `games.sig` rigenerati.

## [2.2.0] - 2026-11-24

### Aggiunto

- **Store giochi**: la voce Store scarica il catalogo `store/games.json` dal ramo `main` e salva i giochi Wren in `/games/<id>.wren` sulla microSD, con verifica SHA-256 prima della scrittura. Runtime sandbox con input, audio e schermo 240x135.
- **Giochi iniziali**: Snake, Pong e Breakout, con titolo, comandi a schermo, `ENTER` per giocare/ripartire ed `ESC` per uscire.
- **Catalogo**: `tools/build_store.py` rigenera `store/games.json` con dimensione e SHA-256; `store/README.md` documenta come aggiungere e pubblicare un gioco.

### Rimosso

- **Giochi compilati**: `ENABLE_MODULE_GAMES=0` nella build pubblica; i giochi si scaricano dallo Store e non occupano più flash.

## [2.1.0] - 2026-11-23

### Aggiunto

- **Zorbo, la mascotte**: nuova voce nel menu principale con alieno procedurale animato (bob, blink, antenne, cuoricini), coccole con `ENTER` e cooldown, affetto 0-100 e punteggio persistente in NVS.
- **Punti da laboratorio**: deauth 10, beacon spam 15, deauth flood 25, evil twin/portal 20, BLE spam 10, jammer IR 5, AirTag spoof 15. I punti arrivano solo dopo il `legalWarning`, a fine azione e sono fissi (non per pacchetto); Evil Twin richiede almeno 10 s di sessione.
- **Test host**: copertura Unity per tabella punti, clamp di punteggio/affetto, cooldown e wrap di `millis()`.

## [2.0.3] - 2026-11-22

- **Musica/SD**: remount SD, Diagnostica e fallback `/music`/`/Music` della 2.0.2 restano disponibili.
- **Cover**: il buffer 64x64 passa a RGB332 (4 KB, fallback 32x32/2 KB) e viene caricato **dopo** l'avvio del decoder. Corretto anche il packing RGB332: i bit R/G/B non si sovrappongono piu' e la cover mostra i colori giusti. Con gli 8 KB RGB565 allocati prima, l'heap della 2.0.2 non riusciva piu' a creare i buffer MP3 e `connecttoFS` falliva (il brano sembrava non partire).
- **I2S condiviso**: `beginPlaybackLegacy()` reinstalla I2S0 solo se Radio l'ha rilasciato; `endPlaybackLegacy()` lo rilascia per il microfono di Audio. Verificate su hardware le sequenze Radio → Musica e Musica → Audio.
- Tutti i moduli e le funzioni della 2.0.2 restano inclusi e compilati.

## [2.0.2] - 2026-11-21

### Corretto

- **Musica/SD**: aggiunto `storage::remountSD()` (retry con gli stessi pin), schermata “SD non montata” con `R`, diagnostica SD/album/brani e fallback `/data/Music` → `/music` → `/Music`. La SD inserita dopo il boot non richiede più un riavvio.

## [2.0.1] - 2026-11-21

### Corretto

- **Colori**: `src/core/Orbit.cpp` (`ditherSpan`) passa i colori RGB565 nativi a `pushImage()` con il cast `lgfx::rgb565_t`; M5GFX non inverte più i byte. Verificato con test host.
- **IR lento**: `listRemotes` usa una sola `listEntries()` (niente `exists` per file), `openRead` apre direttamente, cache di preferiti/marche/conteggi, NVS scritta solo se cambia, parser a 1024 B. Guadagno stimato ~2,1× su Cerca/Database e ~2,4× su Altro.

## [2.0.0] - 2026-11-21

### Aggiunto

- **IR completo su SD**: 2.255 file, 8 categorie (TV, Clima, Audio, DVD, Proiettore, Console, Universale, Altro), parser a righe, preferiti con backend e ricerca per categoria/marca.
- **Radio estesa**: playlist `/radio/stations.txt`, metadati ICY, registrazione WAV a fette, `decoderRunning()` senza allocare il decoder.
- **Audio**: FFT 512 punti, registratore WAV 16 kHz, voice memo in streaming, gestione ES8311/I2S.
- **BLE HID + Bad BLE**: tastiera BLE con pairing, link cifrato, peer autorizzato e parser Ducky.
- **Utility**: clock NTP/manuale, calendario, note atomiche, calcolatrice, QR e TOTP.
- **WiFi Lab**: PMKID attivo, client monitor, whitelist fail-closed, spettro 2.4 GHz con waterfall e peak decay.
- **WPA-SEC**: upload multipart, potfile reale, TLS con CA e fallback controllato.
- **Sensori**: livella, goniometro, pedometro e torcia LED con gestione sospensione.
- **WiFi+**: Responder LLMNR/NBT-NS/mDNS con SMB2, Karma e Auto-Portal.
- **ESP-NOW**: file a blocchi con CRC/ACK, inbox atomica, comandi whitelisted, clipboard e peer.
- **Menu a hub** (Rete, Bluetooth, Analisi RF, Media, Strumenti, Giochi, Sistema) e 8 icone procedurali.

### Modificato

- **Layout 2.0**: `app0`/`app1` da 2,6875 MB, LittleFS 2,5 MB a `0x570000`. Flash USB una tantum.
- **Ottimizzazioni**: −32 KB di flash, pool fissi per rete/BLE/radar, UI senza ridisegni a riposo, chat senza log del testo.
- **Sicurezza**: BLE HID con cifratura e autorizzazione, WPA-SEC potfile/upload reali, WiFi+ SMB2/overflow, ESP-NOW mutex SD e MAC binding.

### Corretto

- OTA/Config/Logger, buffer WAV, header audio, NTP e Wi-Fi cleanup, LED condiviso, pedometro senza RTC, whitelist fail-closed, `.bak` recovery e QR v6.

## [Unreleased]

### Aggiunto

- **Interfaccia Orbit**: nuova UI a tema spaziale disegnata interamente dal codice, senza asset preimpostati. Sette palette selezionabili (Nova, Aurora, Solar, Ice, Volt, Mono, Paper) applicate a tutto il firmware, font pixel 5x7 proprietario, icone procedurali, header/footer telemetrici con batteria e tacche.
- **Tema colore** in Impostazioni: anteprima live della palette con pianeta e razzo, barra dei sette temi, salvataggio in NVS e in `config.json`.
- **Animazioni di sistema**: title screen con pianeta che sorge e razzo in orbita, boot con rampa/countdown/decollo, carosello orbitale intorno a un pianeta, radar Wi-Fi con sweep e blip, traiettoria di download per l'OTA e anelli di progresso per scansione/connessione Wi-Fi.
- **Helper grafici** `progressRing()`, `trajectory()` e `drawOrbitIcon()` in `display`, riutilizzabili dai moduli.

### Modificato

- `display::header()` e `display::footer()` sono ora barre telemetriche; il footer accetta un valore a destra (es. `P2/3`) al posto del LED.
- I menu usano pannelli con angoli d'accento, ellissi con `textWidth()` e conteggio pagine; il carosello mostra la profondità dei badge e l'indice `nn/nn`.
- I colori storici `display::k*` sono diventati variabili runtime mappate sul tema attivo: i moduli esistenti cambiano palette senza modifiche (con eccezioni puntuali per le tabelle `constexpr`).

## [1.1.0] - 2026-11-15

### Aggiunto

- **Capture** (`src/modules/pcap`, `include/PcapTools.h`, `ENABLE_MODULE_PCAPTOOLS`): browser PCAP in streaming con hex dump, conversione in **hashcat hc22000** (`WPA*01` PMKID + `WPA*02` EAPOL, ESSID dai beacon, dedup, limiti e statistiche) ed estrazione dei soli frame EAPOL; l'estrazione hc22000 gira anche in tempo reale durante lo sniffer.
- **BLE+** (`src/modules/bleext`, `ENABLE_MODULE_BLEEXT`): AirTag/FindMy (rilevamento passivo + spoof dietro `ENABLE_OFFENSIVE`), Flipper finder con barra RSSI, enumerazione GATT su task dedicato con timeout, rilevamento euristico skimmer, wardriving CSV e cattura advertising in CSV + pcap linktype 251.
- **BadUSB** (`src/modules/badusb`, env `cardputer-adv-hid`): parser Ducky/Flipper (`STRING`, `DELAY`, modificatori, tasti speciali, `REPEAT`), esecuzione con avanzamento e abort, script da `/badusb` su SD con esempi in `data/badusb`; richiede TinyUSB (`ARDUINO_USB_MODE=0`) e non emula il mouse.


- **Lettore MP3** (`src/modules/music/`, `ENABLE_MODULE_MUSIC`): riproduce MP3/WAV/FLAC/M4A/AAC/OGG da `/data/Music/<Album>` (microSD, fallback LittleFS) con pausa, brano precedente/successivo, volume a segmenti, barra di avanzamento e passaggio automatico al brano seguente. Il decoder ESP32-audioI2S e il bus I2S sono condivisi con la Web Radio tramite il nuovo `utils/AudioOut` (una sola istanza di `Audio`, speaker rilasciato solo durante la riproduzione).


- **Suite WiFi ampliata** (`src/modules/wifi/WifiMenu.cpp`): voci **AP info**, **Avvia AP** (SSID `Cardputer-AP`, WPA2) e **Spegni WiFi**; sottomenu **WiFi Atks** con **Beacon Spam** (SSID falsi su tutti i canali, 60 s), **Deauth target**, **Deauth Flood** (fino a 24 reti in sequenza) ed Evil Twin/Evil Portal; **Channel Analyzer** con barre per canale 1–13; **Jam Detect** con conteggio di deauth/disassoc e allarme; **Sniffer 802.11** con cattura promiscua, salvataggio in `/captures/wifi_capture.pcap` (PCAP link type 105) e canale che scorre. Frame beacon e deauth adattati da [Bruce](https://github.com/pr3y/Bruce) (AGPL-3.0).
- **Rete**: **Scan Hosts** via tabella ARP lwIP (limita la scansione a /24 se la subnet è più ampia) con **port scan TCP** delle porte più comuni; **TCP Listener** su porta configurabile; **TCP Client** e **TelNET** con console interattiva a schermo (host/porta da tastiera, INVIO invia CR).
- **NetCut/ARP**: porting del modulo Bruce con scansione ARP, **Cut** e **Resume** singolo o globale, **Troll** (poison/restore alternati), lista **VIP** persistente in LittleFS (`/netcut_vip.txt`) e ripristino automatico all'uscita. Usa `esp_wifi_internal_tx` per l'iniezione ARP sul link STA; resta dietro `ENABLE_OFFENSIVE` e avviso legale.
- **BLE**: aggiunte le voci **iOS Spam** e **Android Spam** (stessi payload Apple/Fast Pair già presenti) per allineare i nomi a Bruce.
- **Minecraft 3D** (`src/modules/games/Minecraft.cpp` + `Minecraft.h`): sandbox in prima persona su heightmap 64x64 procedurale (isola con colline, spiagge, pietra e alberi). Rendering 3D via raycast per colonna su framebuffer con shading dal gradiente del terreno, nebbia di distanza, cielo a bande con sole e pattern a scacchiera dei blocchi; HUD con coordinate e blocco selezionato. Comandi ridotti a movimento (W/A/S/D), sguardo (frecce) e piazzamento del blocco puntato (ENTER o B) con scelta tra erba, pietra, legno e sabbia (`1`-`4`); rimossi scavo, inventario, diamanti, portale e punteggio.
- **Indicatore di ricarica** anche sui modelli senza PMIC: `display::chargingLikely()` stima la ricarica dal gradino di tensione della batteria (inserimento/stacco del caricatore); la barra superiore, la schermata Info e la sospensione usano questo stato.
- **Schermata di sospensione** con batteria, percentuale, scritta **IN RICARICA** e fulmine animato quando il caricatore e' collegato. Lo schermo resta acceso a bassa luminosita' durante la ricarica e si spegne dopo 8 s se non c'e' ricarica; si riaccende da solo se il caricatore viene inserito dopo.
- **Scacchi** (`src/modules/games/Chess.cpp`, `Chess.h` e `ChessLogic.h`): partita contro il bot con tre difficolta' selezionabili a inizio partita (Facile, Medio, Difficile; alpha-beta con limite di nodi per la piu' alta). Regole complete: arrocco (con controllo delle case di transito), en passant, promozione automatica a donna, scacco, scacco matto, stallo, materiale insufficiente e regola delle 50 mosse. Comandi: frecce per muovere il cursore, INVIO per selezionare/muovere, `U` per annullare l'ultima coppia di mosse (giocatore + risposta del bot), `H` per lo storico navigabile con notazione semplificata (es. `e2-e4`, `O-O`, `a7xb8Q`). Vittorie persistenti su SD (`chess`). Icona vettoriale di fallback dedicata.
- **Pac-Man** (`src/modules/games/Pacman.cpp` + `Pacman.h`): labirinto 19×11 a tile da 10 px, 4 fantasmi con inseguimento greedy e modalità spaventata (200/400/800/1600 punti), pellet (10) e power pellet (50), 3 vite, livelli progressivi con fantasmi sempre più veloci e record su SD. Controllo con frecce o `w`/`a`/`s`/`d`; icona vettoriale di fallback dedicata.
- Breakout e Doom Lite ora salvano il **record su SD** e lo mostrano nell'HUD, come gli altri giochi: `scores::submit()` a fine partita, alla vittoria e all'uscita.
- Doom Lite più realistico: pareti texturizzate a mattoni con corsi sfalsati e giunti, variazione cromatica per tessera, illuminazione/fog per distanza e lato, pavimento in prospettiva, sfondo con gradiente più profondo, nemici animati (passo di camminata, occhi, bocca, braccia) con lampo bianco quando colpiti, arma con rinculo/bob, indicatore di colpo sul mirino, suoni per sparo/colpo/danno e punteggio (100 per nemico, 500 per settore) con record su SD.
- **Chat BLE** (`src/modules/chat/`, `ENABLE_MODULE_CHAT`): messaggi broadcast tra Cardputer vicini tramite advertising BLE legacy, senza pairing, con nickname configurabile (max 6 caratteri), destinatario predefinito, payload cifrato AES-128-CBC, filtro per nickname, verifica di unicità del nickname, cronologia degli ultimi 8 messaggi e conteggio dei dispositivi attivi. All'ingresso forza l'indirizzo pubblico per non ereditare il MAC random del BLE spam.
- **Notifiche di presenza Chat**: con la Chat aperta il dispositivo annuncia periodicamente il proprio nickname e avvisa con nome e beep quando un peer entra nel raggio. Voce `Notifiche: ON/OFF` nel menu Chat per disattivare annuncio e avvisi (stealth/risparmio); lo stato è salvato in NVS (`chat_notify`).
- Indicatore batteria nella barra superiore: percentuale, colore per livello e stato di carica, visibile in tutte le schermate con header.
- Modulo **Radar** (`src/modules/radar/`, `ENABLE_MODULE_RADAR`): modulo passivo che ricostruisce per comportamento osservato le funzioni del "Wi-Fi & BLE Radar ADV" closed source.
  - *Find BLE*: inseguimento di un singolo beacon/tag con media mobile esponenziale dell'RSSI, distanza stimata con modello log-distanza, gauge circolare, barra a 16 segmenti con Peak Hold, indicatori `WARMER`/`COLDER`/`HOTSPOT`, tic audio in stile contatore Geiger e timeout di link.
  - *Radar BLE*: vista PPI con sweep e blip stabili per MAC, posizionati per intensità di segnale, con elenco dei segnali più forti.
  - *Banda 2.4 GHz*: misura reale dei canali Wi-Fi 1–13 con sniffer promiscuo (frame/s per canale, peak hold), canali advertising BLE 37/38/39 sulla stessa scala di frequenza, riparto TDM del tempo radio e nota di coesistenza.
  - *Presenza CSI*: cattura Channel State Information con calibrazione su ambiente vuoto, spike rejector per gli aggiustamenti di AGC e indicatore di movimento (`ENABLE_RADAR_CSI`).
- Credenziali Wi-Fi in namespace NVS dedicato `cpfw-net`, cancellabili da menu.
- **Aggiornamento OTA via WiFi** (`include/OtaUpdate.h` + `src/utils/OtaUpdate.cpp`, voce **Impostazioni → Aggiorna firmware**): connette la rete salvata, scarica `flasher/bin/firmware.bin` dal ramo `main` del repository GitHub via HTTPS e lo scrive nella partizione OTA inattiva con `Update.h`. Mostra percentuale e MB scaricati, `` ` `` annulla senza toccare il firmware in esecuzione, al termine riavvia. URL fisso, firmware non firmato: vedi i limiti noti.
- `partitions.csv`: layout dual-OTA con `app0`/`app1` da 2 MB e `otadata`, LittleFS invariata a `0x410000`. Consente gli update OTA senza rischiare il firmware attivo.
- Nuova voce **Impostazioni > Rete WiFi**: scanner delle reti (SSID, RSSI, canale, cifratura), scelta dall'elenco, inserimento della sola password, salvataggio in NVS, test di connessione (IP/gateway/RSSI), inserimento manuale per reti nascoste e cancellazione delle credenziali.
- `utils/WifiSetup` (`include/WifiSetup.h` + `src/utils/WifiSetup.cpp`): unico punto che salva la password Wi-Fi (namespace `cpfw-net`), usato da Impostazioni > Rete WiFi.
- `utils/TextInput` (`include/TextInput.h` + `src/utils/TextInput.cpp`): editor di testo a schermo condiviso (campi normali, password mascherate, valori numerici), usato dalla configurazione rete e dalla ricerca IR.
- IR, ispirato a [Ultimate-Remote](https://github.com/geo-tp/Ultimate-Remote): voce **Cerca** che filtra per marca o modello su tutto il database `.ir` (sottostringa case-insensitive, massimo 40 risultati, `*` sui preferiti).
- IR: **tasti rapidi** nel telecomando — `P` Power, `M` Mute, `=`/`+` Volume +, `-` Volume −, `C` Canale +, `X` Canale −; il tasto seleziona il comando e lo invia, `ENTER` ripete.
- IR: **Riprendi** ultimo telecomando aperto come prima voce del menu, salvato in NVS (`ir-fav`/`last`).
- `MenuManager::selectIndex()` per spostare la selezione da codice (usato dalle scorciatoie IR).
- **Sospensione automatica** per inattività (`include/PowerTimer.h` + `src/core/PowerTimer.cpp`): timeout configurabile da Impostazioni (30 s, 1, 2, 5, 10, 15, 30 min o disattivato), preavviso di 10 s con attenuazione annullabile con qualsiasi tasto, poi sospensione software (retroilluminazione spenta, CPU a 80 MHz) e risveglio al primo tasto. Il timer è agganciato a `Navigation::poll()` (unico punto), si azzera a ogni tasto e riallinea lo stato della tastiera dopo il preavviso per non generare eventi fantasma. `powertimer::Hold` sospende il timer nelle schermate di monitoraggio (radar, banda, CSI, voli).
- Menu principale, menu Giochi e menu IR a carosello orizzontale animato: card centrale grande, anteprime laterali, indicatori di pagina e navigazione circolare con `,`/`/` o `;`/`.`.
- Quattro nuovi giochi: Flappy (fisica, tubi, record), Simon (sequenze con quattro pad colorati), Minesweeper (9x7, 10 mine, bandiere, flood fill, vittorie persistenti) e Connect 4 (7x6, IA con mosse vincenti/blocco, vittorie persistenti).
- Nuove icone vettoriali di fallback per Flappy, Simon, Minesweeper, Connect 4 e Preferiti.
- IR: preferiti persistenti in NVS (`ir-fav`, massimo 20) con `F` nel menu comandi e nella schermata scanner.
- IR: scanner Power per marca, ispirato a Ultimate-Remote: carica ogni telecomando, invia il comando Power/standby, permette di ripetere, cambiare file e salvarlo nei preferiti.
- IR: voce Preferiti nel menu principale, scanner per marca e indicatore `*` sui telecomandi preferiti.
- `MenuManager::setTextHandler` per gestire tasti stampabili senza uscire dal menu.
- **Modulo Radio** (`src/modules/radio/`, `ENABLE_MODULE_RADIO`): web radio MP3/AAC su HTTP con decoder `esphome/ESP32-audioI2S`. Cinque stazioni (SomaFM Groove Salad / Drone Zone / Lush, Radio Paradise, FIP), volume `;`/`.`, `ENTER` ferma. Il decoder prende il bus I2S: `M5.Speaker.end()` durante l'ascolto e `begin()` all'uscita; i pin I2S si leggono a runtime da `M5.Speaker.config()` (`pin_bck`, `pin_ws`, `pin_data_out`). Timer di spegnimento sospeso durante l'ascolto.
- Bussola a heading relativo (`include/Compass.h` + `src/core/Compass.cpp`): integrazione del giroscopio BMI270 con bias misurato a fermo e deadband.
- Radar: **freccia direzionale** nel finder BLE (24 settori da 15° che accumulano il picco di RSSI per heading, `LOCKED` entro ±20°, copertura in percentuale) e **tic Geiger** con intervallo e tono legati alla distanza.
- Radar: vista **Banda 2.4 GHz** riscritta come macchina a stati non bloccante: un canale per finestra con cornice che scorre, fase BLE, picchi e disegno a ~25 fps (prima misurava tutto e poi aspettava, sembrando in scansione continua).
- Radar: animazione fluida anche nel PPI, grazie al disegno durante la finestra di scansione (`scanWindow` con callback a 40 ms).
- Radar: **Sensibilità** configurabile (Radar > Sensibilità, livelli 1–5, persistita in NVS come `radar_s`) che regola la pendenza della curva distanza→frequenza del tic: con 5 il bip accelera già a media distanza, con 1 solo da molto vicino. La schermata mostra l'anteprima del tic a −70/−55/−40 dBm, e il finder indica il livello nel footer (`S3`). Nuovo helper `beepIntervalMs()` condiviso fra finder e anteprima.

### Modificato

- **Licenza**: il progetto passa da MIT a **AGPL-3.0** per includere le funzioni e parti di codice adattate da Bruce (AGPL-3.0). Aggiornati `LICENSE`, README e crediti.
- **Partizioni**: due slot app da **2,5 MB** (`app0` a `0x10000`, `app1` a `0x290000`) e LittleFS da **2,875 MB** a `0x510000` (era `0x410000`, 3,9 MB). Il nuovo layout libera ~500 KB per la suite WiFi/BLE; richiede un flash USB una tantum con tabella e LittleFS aggiornate. Aggiornati `manifest.json` (offset `5308416`) e documentazione del flasher.
- **Pezzi degli scacchi disegnati come sprite** (`src/modules/games/Chess.cpp`): al posto delle lettere dentro un cerchio, ogni pezzo (pedone, torre, cavallo, alfiere, donna, re) usa una sagoma pixel-art 11×11 con contorno automatico, bianca o nera, riconoscibile a colpo d'occhio.
- **Sospensione al posto del deep sleep** (`src/core/PowerTimer.cpp`): la Cardputer ADV non configurava alcuna sorgente di risveglio, quindi dopo lo spegnimento automatico il dispositivo non si riaccendeva piu'. Ora la sospensione e' software (retroilluminazione spenta, CPU a 80 MHz) e il risveglio avviene al primo tasto della tastiera o G0, senza perdita di stato; GPIO0 non viene usato come unica sorgente per evitare la modalita' download.
- **Rotazione dei giochi robusta** (`GamesMenu::enterGameDisplay`): non si forza piu' l'indice 1, che su Cardputer ADV puo' corrispondere al portrait. Si provano le quattro rotazioni finche' il framebuffer non e' orizzontale (240x135), mantenendo il ripristino della rotazione dell'utente all'uscita.
- `partitions.csv`: da un solo slot app da 4 MB a due slot da 2 MB (`app0`/`app1`) per abilitare l'OTA. I device già flashati devono fare un flash USB una tantum del nuovo layout; LittleFS resta a `0x410000`, quindi i dati non si spostano.
- `SettingsMenu`: elenco dei moduli attivi scrollabile (6 voci su 5 righe visibili) con indicatore di posizione.
- Il menu principale e il menu Giochi non usano piu' la griglia 3x2: il carosello mostra una voce alla volta con le adiacenti in anteprima.
- Il menu Telecomandi usa una griglia 3 colonne; marche e file restano liste/griglie per una consultazione piu' rapida.
- Chat BLE: protocollo v2 con messaggi da 15 caratteri, chiave derivata da mittente/destinatario e verifica del nickname prima del salvataggio.
- README e CHANGELOG aggiornati con i nuovi comandi, i giochi, le funzioni IR, il modulo Radar, i flag e i limiti noti.

### Corretto

- **Flicker dello schermo**: il framebuffer 16 bpp (240×135, ~63 KB) veniva allocato solo in memoria DMA e, se l'allocazione falliva (tipico dopo attivita' WiFi/BLE o al cambio rotazione), la UI ripiegava sul disegno diretto causando sfarfallio. Ora `display` riusa lo sprite quando le dimensioni non cambiano, ripiega su heap normale (`setBuffer` + `heap_caps_malloc`, liberato al cambio), annulla la rotazione se il nuovo buffer non e' allocabile e riporta lo stato in *Info dispositivo*.
- **Ridisegni inutili**: menu principale e schermate di dialogo ridisegnavano a 16–25 ms anche senza input. Ora si ridisegnano solo su eventi, cambi di selezione, fine animazione del carosello e aggiornamento batteria (1 s nei menu, 500 ms nei dialoghi), riducendo traffico SPI e rischio di tearing.
- **Giochi in verticale**: all'apertura i giochi potevano apparire ruotati di 90 gradi perche' veniva applicato l'indice 1 indipendentemente dal modello; ora viene scelta una rotazione orizzontale verificando `display::width() > display::height()`.
- **Dispositivo che non si riaccendeva** dopo lo spegnimento automatico: sostituito il deep sleep senza wake source con la sospensione software descritta sopra.
- **Crash entrando in Infrarossi e Giochi** (schermata nera e riavvio): era stack overflow del task dei menu, non un bug dei moduli. Il panic lo confermava (`Stack canary watchpoint triggered (loopTask)`). `display::drawIcon` teneva 4352 byte di buffer locali e i menu a carosello con molte icone **senza BMP** (Infrarossi 5 su 6, Giochi 8 su 10) passano dal fallback vettoriale, superando gli 8 KB di stack. Correzioni: buffer di `drawIcon` resi statici (−4 KB di stack per icona) e `ARDUINO_LOOP_STACK_SIZE=16384` (verificato nell'ELF: literal `0x4000`). *Info dispositivo* mostra ora lo **stack residuo minimo** per accorgersi in anticipo di un margine troppo stretto.

## [1.0.0] - 2026-10-31

### Aggiunto

- Struttura PlatformIO per M5Stack Cardputer ADV (ESP32-S3FN8, 8 MB, no PSRAM).
- Menu gerarchico con icone BMP 32x32, fallback vettoriale, breadcrumb e scrollbar.
- Framebuffer 16 bpp con rotazione configurabile e gestione display senza flicker.
- Storage LittleFS + microSD con fallback automatico e logger seriale.
- Configurazione persistente NVS, maschera moduli runtime, export/import JSON.
- Modulo Impostazioni: luminosità, rotazione, info chip/batteria/heap, moduli, reset.
- Giochi: Tetris (7 pezzi, ghost, livelli, hard drop), Breakout (3 vite, mattoni, rimbalzo angolare), Doom Lite (raycaster con 3 mappe, nemici, arma, HUD), Snake, Pong e 2048 con record persistenti su microSD.
- Menu principale a griglia di icone con navigazione a due assi e pagine.
- Modulo microSD: file browser con anteprima testuale, info spazio, screenshot BMP, backup di configurazione e punteggi, visualizzazione record.
- Modulo IR: parser Flipper `.ir`, NEC/NECext, Samsung32, LG, Sony/SIRC, RC5/RC5X, RC6, JVC, Kaseikyo (Panasonic), RCA, raw, TV-B-Gone, jammer opzionale, learn disabilitato di default.
- Modulo BLE: scanner con deduplica e dettagli; spam con MAC casuale e modalita' Random, Apple, Samsung, Google Fast Pair e Windows SwiftPair, durata/intervallo da configurazione.
- Modulo Wi-Fi: scanner asincrono con dettagli; deauth raw 802.11 (max 60 s), evil twin, evil portal con DNS captive e credenziali solo in RAM.
- Database IR con 307 file `.ir` e 38 cartelle: 32 marche TV complete, 5 parziali e 3 coperte dalla cartella Universale; include Kaseikyo Panasonic e fallback raw Pronto.
- Flasher PowerShell con installazione automatica di esptool e flasher web ESP Web Tools.
- Ambiente PlatformIO `cardputer-adv-offensive` per build di test con `ENABLE_OFFENSIVE=1`, pubblicabile nel flasher con `build.ps1 -Offensive`.
- README con build, flash, comandi, struttura, limiti e avviso legale.
- Build pubblica e offensiva verificate: 1.519.433 B e 1.598.569 B di flash usata; LittleFS da 3,9 MB con 307 file IR.

### Corretto

- LittleFS portata a 3,9 MB e rinominati due file oltre 32 caratteri: l'immagine include ora tutti i 307 file IR senza errori di spazio o di nome. Richiede il reflash di `partitions.bin` e `littlefs.bin` (il flasher lo fa automaticamente).
- I comandi parsed sono marcati come supportati solo se il protocollo è riconosciuto; prima venivano tutti mostrati come `[n/d]`.
- Indirizzi e comandi Flipper a 4 byte vengono letti in little-endian: NECext, Kaseikyo, Samsung32 e gli altri protocolli usano ora il valore corretto anche per address/command a 16 bit.
- Corretto il puntatore al font in 2048 che impediva la compilazione con M5GFX.

### Licenza

- Aggiunta licenza MIT per il firmware; database IR CC0 1.0 con attribuzione in `data/ir/SOURCES.txt`.

### Sicurezza

- `ENABLE_OFFENSIVE=0` di default: le funzioni offensive non sono compilate nella build pubblica.
- Avvisi legali obbligatori prima di ogni trasmissione offensiva.
- Credenziali del portale mai persistite, mostrate solo come conteggio, cancellate all'uscita.
- Nessun dato sensibile viene scritto su NVS, LittleFS o SD.

### Limitato / noto

- Payload BLE di esempio: gli identificativi dei dispositivi cambiano nel tempo.
- IR: nessun codice TV dedicato per Skyworth, OnePlus e Realme (usare Universale); ASUS, Huawei, Majestic, Trevi e Inno-Hit hanno copertura parziale o non-TV.
- IR learn richiede un ricevitore esterno (non incluso).
- Doom Lite senza texture e con IA nemica semplice.
- I record dei giochi vengono salvati su microSD; senza SD non sono persistenti.
- Non eseguito su hardware reale in questa fase: verificare pin SD, IR e comportamento radio sul dispositivo.
