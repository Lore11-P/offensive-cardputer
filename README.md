# OrbitOS 3.0

Firmware per **M5Stack Cardputer ADV** (ESP32-S3FN8, 8 MB flash, 512 KB SRAM,
**senza PSRAM**), scritto in **C++17 su ESP-IDF 5.4**, senza Arduino.
Versione applicativa **3.0.0**.

> **Avviso legale**
> Il firmware include deauth Wi-Fi, beacon/SSID spam, evil twin/portal,
> BLE spam e jammer IR. Ogni azione offensiva mostra **prima** una schermata
> di avviso: usala solo su reti e dispositivi tuoi, in casa o in un laboratorio
> RF isolato. Disturbare reti altrui, intercettare credenziali o spacciarsi
> per un altro access point è reato in Italia e in molti altri Paesi.
> Dettagli in `docs/AVVISO-LEGALE.md`.

## Screenshot

[![Riepilogo test BitChat: foto ricevute e salvate su SD](docs/screenshots/bitchat-photos-summary.png)](docs/screenshots/bitchat-photos-test.png)

BitChat: 41.528 B (89/89 frammenti, `drop=0`) e 17.666 B (38/38) ricevute, salvate in `/sd/photos` e aperte dal browser SD. Clicca l'immagine per il log COM5 completo.

## Funzioni

- **Home e UI**: carosello a icone, sette temi, rotazione, batteria reale,
  screenshot BMP, SD browser e backup impostazioni.
- **Store**: catalogo firmato ECDSA P-256, SHA-256, download dei giochi Wren
  su LittleFS; i `.wren` 2.x su `/sd/games` restano eseguibili.
- **Giochi**: 17 giochi nativi + giochi Wren dello Store, punteggi in NVS.
- **Musica**: codec ES8311 + I2S, MP3 (minimp3) e WAV, album, cover 64×64,
  pausa, volume e cambio brano. Nomi file lunghi con FATFS LFN + UTF-8.
- **BLE**: scanner con nome/MAC/RSSI, BLE spam Random/Apple/Samsung/Google/
  Windows e Chat BLE con protocollo 2.x.
- **WiFi**: scanner, AP info, analizzatore canali, deauth target/flood,
  beacon/SSID spam con template completo e RSN, evil twin + captive portal.
- **IR**: database Flipper `.ir` su SD/LittleFS, NEC/Samsung/Sony/RC5/RC6/LG/
  JVC/Kaseikyo/RCA/raw, invio RMT 38 kHz su GPIO44, preferiti e jammer.
- **Strumenti**: orologio, note, calcolatrice, TOTP, QR, info e SD browser.
- **Zorbo**: mascotte procedurale con punteggi NVS, assegnati solo dopo
  l'avviso legale e a fine azione.

## Build e flash

```powershell
powershell -ExecutionPolicy Bypass -File tools\idf.ps1 build
powershell -ExecutionPolicy Bypass -File tools\build_offensive.ps1
```

Per flashare su COM5:

```powershell
powershell -ExecutionPolicy Bypass -File tools\build_offensive.ps1 -Flash -Port COM5
```

Il flash scrive solo app e otadata: NVS, LittleFS e i dati sulla SD restano
intatti. La tabella partizioni è ancora quella 2.x.

### Deauth e IDF 5.4

IDF 5.4 blocca i frame deauth con un controllo chiuso in `libnet80211.a`.
Il binario consegnato viene patchato dopo la build da `tools/patch_raw_tx.py`
(prologo della funzione → `movi.n a2,0; retw.n`) e `esptool elf2image`
rigenera checksum e SHA-256. La trasmissione è verificata con
`deauth-tx=OK`. Un `idf.py build` normale produce un binario **senza** deauth:
usare `tools/build_offensive.ps1`.

## Test

Il selftest seriale (`ORBIT_DIAG_SELFTEST`) verifica display 240×135,
framebuffer 16bpp, codec ES8311, NVS, microSD, LittleFS, playback MP3 reale,
scan WiFi, raw TX e scan BLE. Risultati e comandi in
`docs/TEST-3.0-SERIALE.md`.

## Dati utente

- NVS, LittleFS e `/games` sulla SD non vengono cancellati.
- La LittleFS non viene più formattata automaticamente se il mount fallisce.
- Le impostazioni 2.x (luminosità, tema, rotazione, nickname) vengono
  importate dal namespace `cardputer-fw`.

## Limiti

Vedi `COSA-NON-FATTO.md`. In sintesi: Web Radio, BLE HID/BadUSB, BLE+,
WiFi Lab/WPA-SEC, Capture/PCAP, Radar/CSI, Sensori/IMU, ESP-NOW, USB file
transfer, OTA e Store nativo non sono portati. I giochi Wren sono sandbox
2D senza filesystem/rete.

## Struttura

```
firmware/            progetto ESP-IDF 3.0 (main + components)
firmware/components/ orbit_app, orbit_audio, orbit_ble, orbit_wifi,
                     orbit_ir, orbit_tools, orbit_store, orbit_wren, ...
src/                 firmware 2.x Arduino (legacy, riferimento)
store/               catalogo giochi e tool di firma
tools/               build, flash, patch deauth, serial log
docs/                architettura, stato, test, avviso legale
```

---

# Legacy - ORBIT OS v2.0.3

Firmware modulare per **M5Stack Cardputer ADV** (ESP32-S3FN8, 8 MB flash, **senza PSRAM**), scritto in C++17 con PlatformIO/Arduino. Interfaccia a menu con icone, navigazione da tastiera e moduli attivabili/disattivabili a runtime.

> **Avviso legale**
> Il firmware include moduli radio e IR. Le funzioni offensive (BLE spam, deauth Wi-Fi, evil twin, evil portal, jammer IR) sono **disabilitate di default** (`ENABLE_OFFENSIVE=0`) e nella build pubblica non vengono nemmeno compilate. L'uso di trasmissioni radio non autorizzate, il disturbo di reti altrui e la raccolta non consensuale di credenziali sono reati in Italia e in molti altri Paesi. Usa questo progetto **solo su dispositivi e reti tuoi**, oppure in un ambiente RF isolato con autorizzazione scritta. L'autore non si assume alcuna responsabilità per usi impropri.

## Novità 2.0.3

- **Musica 1.21**: ripristinato il percorso di riproduzione della 1.21 (`beginPlaybackLegacy`/`endPlaybackLegacy`) e riallineate le librerie M5Unified 0.2.29 / M5GFX 0.2.36. Restano il remount SD, la Diagnostica e il fallback `/music` → `/Music` introdotti nella 2.0.2.
- **Cover**: buffer RGB332 da 4 KB (fallback 32×32/2 KB) caricato dopo il decoder, con packing R/G/B corretto; con gli 8 KB RGB565 caricati prima, l'heap della 2.0.2 faceva fallire `connecttoFS` e il brano non partiva.
- **I2S condiviso**: la Musica reinstalla I2S0 solo se Radio l'ha rilasciato e lo rilascia all'uscita. Risolte le sequenze Radio → Musica (prima muta) e Musica → Audio (il microfono non trovava piu' il bus).
- **Nessuna funzione 2.0.2 rimossa**: IR, Radio, Audio, BLE HID, Utility, WiFi Lab, WPA-SEC, Sensori, WiFi+ ed ESP-NOW restano invariati.

## Novità 2.0.2

- **Musica/SD**: `storage::remountSD()` con retry, schermata “SD non montata” con `R`, diagnostica album/brani e fallback di sola lettura `/data/Music` → `/music` → `/Music`. Se la SD viene inserita dopo il boot, la libreria compare senza riavvio.

## Novità 2.0.1

- **Colori corretti**: `ditherSpan()` converte i colori RGB565 nativi con `lgfx::rgb565_t`; niente più byte invertiti in cielo/sfondi.
- **IR più veloce**: una sola enumerazione per cartella, niente `exists` per file, cache di marche/conteggi/preferiti, NVS solo se cambia, parser a 1 KB (~2,1× stimato).

## Novità 2.0.0

- **10 nuovi moduli**: IR completo su SD, Radio con playlist/ICY/REC, Audio (FFT/REC/memo), BLE HID + Bad BLE, Utility (clock/note/calcolatrice/QR/TOTP), WiFi Lab (PMKID/client/spettro), WPA-SEC, Sensori (livella/goniometro/pedometro/torcia), WiFi+ (Responder/Karma/Auto-Portal), ESP-NOW.
- **Menu a hub**: Rete, Bluetooth, Analisi RF, Media, Strumenti, Zorbo, Store, Sistema.
- **Ottimizzazioni**: −32 KB di flash, ridisegni UI eliminati a riposo, pool fissi per WiFi/BLE/radar, chat senza log in chiaro.
- **Layout 2.0**: due slot app da 2,6875 MB e LittleFS da 2,5 MB. Richiede un **flash USB una tantum** con la nuova tabella partizioni; il vecchio LittleFS a `0x510000` non viene più letto (il database IR completo vive su SD).
- **Correzioni di sicurezza**: BLE HID richiede link cifrato e peer autorizzato; WPA-SEC valida il formato reale del potfile; WiFi+ corregge SMB2/overflow; ESP-NOW serializza la SD e vincola i pacchetti al MAC.


## Stato dei moduli

| Componente | Stato | Note |
|---|---|---|
| Menu principale / UI / navigazione | ✅ | Carosello orizzontale a icone con animazione, griglia, breadcrumb e liste scrollabili |
| Impostazioni | ✅ | Luminosità, rotazione, **spegnimento automatico**, info dispositivo, **rete WiFi** (scansione + password), moduli on/off, export/import JSON, reset |
| Store giochi | ✅ | Catalogo GitHub firmato ECDSA P-256, giochi Wren scaricati su microSD, SHA-256, sandbox senza file/rete; i 17 giochi compilati sono stati rimossi dalla build. |
| Infrarossi | ✅ | Parser `.ir` Flipper, ricerca per nome, preferiti, ripresa ultimo telecomando, tasti rapidi, scanner Power, TV-B-Gone, jammer opzionale, learn disabilitato |
| BLE | ✅ | Scanner passivo/attivo, spam Random/Samsung/Google/Windows opzionale |
| Chat BLE | ✅ | Messaggi cifrati AES e filtrati per destinatario, notifiche di presenza, nickname unico e cronologia locale |
| Wi-Fi | ✅ | Scanner reti, deauth/evil twin/evil portal opzionali |
| Radar Wi-Fi/BLE | ✅ | Finder BLE hot/cold con HUD stile contatore Geiger, radar PPI, vista banda 2.4 GHz con TDM Wi-Fi/BLE, presenza CSI sperimentale |
| Web Radio | ✅ | 5 stazioni HTTP MP3 con decoder ESP32-audioI2S, volume, stato; usa il bus I2S dello speaker |
| Musica | ✅ | Lettore MP3/WAV/FLAC/OGG/M4A da `/data/Music` sulla microSD: album, cover 64x64 opzionale, pausa, cambio traccia, volume, barra di avanzamento; decoder condiviso con la web radio |
| Capture | ✅ | Browser PCAP on-device, export hashcat hc22000 (PMKID/EAPOL) e pcap dei soli EAPOL |
| BLE+ | ✅ | AirTag/FindMy, Flipper finder, enumerazione GATT, skimmer detect, wardriving CSV, cattura BLE (CSV + pcap 251) |
| BadUSB | ✅ solo env `hid` | Script Ducky/Flipper da `/badusb`, tastiera HID via TinyUSB (nessun mouse) |
| Aggiornamento OTA | ✅ | Da WiFi: scarica manifest, `firmware.bin` e firma ECDSA P-256, verifica SHA-256 e firma, poi scrive nella partizione inattiva; richiede il layout dual-OTA (`partitions.csv`) |
| microSD | ✅ | File browser, info spazio, screenshot BMP, backup config e punteggi |
| Database IR | ✅ | **2.255 file .ir su SD**, 8 categorie (TV, Clima, Audio, DVD, Proiettore, Console, Universale, Altro); fallback LittleFS con 309 file. Verifica i codici sui tuoi apparecchi |
| Moduli 2.0 | ✅ | IR completo, Radio+ (playlist/ICY/REC), Audio (FFT/REC/memo), BLE HID/Bad BLE, Utility (clock/note/QR/TOTP), WiFi Lab (PMKID/client/spettro), WPA-SEC, Sensori, WiFi+ (Responder/Karma/Portal), ESP-NOW |
| Asset icone 32×32 | ✅ | BMP 24 bit generati, con fallback se assenti |
| Test automatici host | ✅ | 19 test Unity (core, mascotte, store, Wren) in `pio test -e native`. |

## Funzionalità

- **Menu gerarchico** con carosello orizzontale animato, card centrale e anteprime laterali; le viste con molti elementi usano griglie o liste con auto-repeat.
- **Display** 240×135 in landscape, framebuffer 16 bpp (nessun flicker), interfaccia "Orbit" con sette palette selezionabili (Nova, Aurora, Solar, Ice, Volt, Mono, Paper), font pixel 5x7 disegnato dal codice e grafica procedurale (pianeti, razzi, radar); rotazione configurabile.
- **Batteria**: indicatore nella barra superiore con percentuale, colore per livello e stato di carica. Sui modelli senza PMIC (Cardputer/ADV) la ricarica viene stimata dalla tensione della batteria, perche' il chip di carica non e' leggibile.
- **Storage** LittleFS + microSD opzionale (`/sd`), con fallback automatico e file browser.
- **Configurazione** in NVS, export/import JSON (`/config.json`) senza dati sensibili; backup e screenshot su SD.
- **Giochi Wren** in sandbox con ESC, download da Store e verifica SHA-256; nessun accesso a file, rete o OS.
- **Scacchi** giocatore contro bot con tre difficolta' scelte a inizio partita, regole complete (arrocco, en passant, promozione, matto, stallo), annullamento dell'ultima coppia di mosse e storico navigabile.
- **Minecraft 3D** (`src/modules/games/Minecraft.cpp`): sandbox in prima persona su heightmap procedurale (isola con colline, spiagge, pietra e alberi). Render 3D via raycast per colonna con shading, nebbia e scacchiera dei blocchi; movimento W/A/S/D, sguardo con le frecce e piazzamento del blocco puntato con ENTER. Nessun obiettivo e nessun punteggio: solo movimento e costruzione.
- **IR**: NEC/NECext, Samsung32, LG, Sony/SIRC, RC5/RC5X, RC6, JVC, Kaseikyo (Panasonic), RCA e comandi raw; preferiti in NVS, scanner Power per marca e anteprima dei telecomandi.
- **IR UX**: Premi `F` in un telecomando per aggiungere/togliere il preferito. Lo scanner invia il tasto Power di ogni file e permette di salvarlo con `F`, ispirato a Ultimate-Remote.
- **IR ricerca**: la voce **Cerca** interroga tutto il database per marca o modello (sottostringa, senza distinzione di maiuscole) e mostra i telecomandi trovati, senza navigare cartella per cartella.
- **IR tasti rapidi**: dentro un telecomando `P` = Power, `M` = Mute, `=`/`+` = Volume +, `-` = Volume −, `C` = Canale +, `X` = Canale −. Il tasto sposta la selezione sul comando, lo invia e `ENTER` lo ripete.
- **IR ripresa**: l'ultimo telecomando aperto compare come prima voce ("Riprendi marca/modello") ed è salvato in NVS.
- **BLE**: scansione con nome, MAC e RSSI; spam con MAC casuale e modalità Random, iOS (Apple), Apple AirPods, Samsung, Android (Fast Pair), Google Fast Pair e Windows SwiftPair.
- **Chat BLE**: messaggi brevi (max 15 caratteri) scambiati via advertising BLE legacy, senza pairing, con payload cifrato AES-128-CBC. Ogni messaggio è indirizzato a un nickname: il destinatario lo decritta e lo mostra, gli altri lo ignorano. `ENTER` scrive, `` ` `` esce; il menu Chat permette di cambiare nickname (max 6 caratteri, con verifica di unicità via BLE) e destinatario predefinito, e mostra i dispositivi vicini. Con la Chat aperta il dispositivo annuncia il proprio nickname ogni pochi secondi e avvisa quando un peer entra nel raggio; la voce `Notifiche: ON/OFF` disattiva annuncio e avvisi (utile in stealth o per risparmiare batteria). La cronologia locale conserva gli ultimi 8 messaggi. All'ingresso forza l'indirizzo pubblico, così il filtro dei propri pacchetti resta corretto anche dopo BLE spam.
- **Wi-Fi**: scanner con dettagli; AP info, avvio access point e spegnimento radio; **WiFi Atks** con beacon spam, deauth target (60 s), deauth flood multi-target e evil twin/portal con credenziali **solo in RAM** e cancellate all'uscita; **Scan Hosts** con tabella ARP e port scan TCP; **NetCut/ARP** con cut, resume, troll e lista VIP persistente; **TCP Listener**, **TCP Client** e **TelNET**; **Channel Analyzer**, **Jam Detect** e **Sniffer 802.11** con salvataggio PCAP su SD (link type 105).
- **Radar**: modulo passivo (nessuna trasmissione). *Find BLE* insegue un singolo beacon/tag con media mobile dell'RSSI, distanza stimata dal modello log-distanza, gauge, barra a 16 segmenti con Peak Hold e indicatori `WARMER`/`COLDER`/`HOTSPOT`, con **bussola** (gyro BMI270) e freccia verso la direzione stimata. La voce *Sensibilità* (livelli 1–5, salvata in NVS) regola quanto rapidamente il tic accelera con la distanza: 5 = reattivo già a media distanza, 1 = solo da molto vicino; la schermata mostra l'anteprima in ms a −70/−55/−40 dBm. *Radar BLE* mostra tutti i dispositivi come blip su un PPI con sweep continuo, ancorati al mondo tramite la bussola. *Banda 2.4 GHz* misura i canali Wi-Fi 1–13 con lo sniffer promiscuo in modo continuo (cornice che scorre sui canali, fase BLE, picchi) e sovrappone i tre canali advertising BLE 37/38/39 sulla stessa scala di frequenza, dichiarando il riparto TDM del tempo radio. *Presenza CSI* usa il motore Channel State Information dell'ESP32-S3 con calibrazione su ambiente vuoto.
- **Sospensione automatica**: dopo un tempo configurabile di inattività (30 s, 1, 2, 5, 10, 15 o 30 min, oppure disattivato) il dispositivo **abbassa la luminosità** (12/255) e, se non arriva un tasto entro 10 secondi, sospende schermo e CPU (80 MHz). La Cardputer ADV non ha una sorgente di risveglio per il deep sleep, quindi la sospensione e' software e si riattiva al primo tasto (tastiera o G0), senza perdere lo stato. Durante la sospensione appare la batteria con la scritta **IN RICARICA** se il caricatore e' collegato; lo schermo si spegne dopo 8 secondi se non c'e' ricarica. Nelle schermate di sola osservazione (radar, banda, CSI, radio) il timer è sospeso.
- **Web Radio**: stazioni pubbliche in MP3 su HTTP (`SomaFM Groove Salad/Drone Zone/Lush`, `Radio Paradise`, `FIP`). `;`/`.` regolano il volume, `ENTER` ferma, `` ` `` esce. Il decoder prende il bus I2S dello speaker: durante l'ascolto `M5.Speaker` è chiuso (quindi niente beep del radar) e viene riaperto all'uscita. I pin I2S si leggono a runtime da `M5.Speaker.config()`.
- **Rete WiFi**: configurazione in **Impostazioni → Rete WiFi**. Scansiona le reti vicine (SSID, RSSI, canale, cifratura, `*` = aperta), fa scegliere la rete dall'elenco, chiede solo la password e la salva; in alternativa permette l'inserimento manuale dell'SSID (reti nascoste), il test di connessione con IP/gateway/RSSI e la cancellazione delle credenziali.
- **Aggiornamento OTA via WiFi**: **Impostazioni → Aggiorna firmware** connette la rete salvata, scarica `flasher/bin/firmware.bin` dal ramo `main` di [github.com/Lore11-P/offensive-cardputer](https://github.com/Lore11-P/offensive-cardputer) via HTTPS e lo scrive nella partizione OTA inattiva con `Update.h`, mostrando percentuale e dimensione; `` ` `` annulla senza toccare il firmware in esecuzione. Al termine il dispositivo si riavvia sulla nuova build. Per aggiornare il device basta quindi pubblicare un nuovo `flasher/bin/firmware.bin` sul ramo `main`.

## Musica (MP3 locali)

Il menu **Musica** mostra prima gli album presenti in `/data/Music` della
microSD: ogni sottocartella e' un album e i file audio sciolti nella root
compaiono nella voce **Senza album**. `WAV`, `FLAC`, `M4A`, `AAC`, `OGG`/`OPUS`
sono accettati; la SD e' il supporto consigliato per la capacita'. Se la SD non
e' montata viene usata `/data/Music` su LittleFS, utile solo per pochi file di
prova.

Dentro un album la cover opzionale e' `cover.cvr`: 64x64 pixel in RGB565
little-endian, 8192 byte esatti (4096 pixel x 2 byte). Senza cover il lettore
disegna un segnaposto procedurale.

Tasti: nell'elenco album `ENTER` apre l'album e `` ` `` torna indietro; nel
lettore `ENTER` pausa/riprendi, `,`/`/` brano precedente/successivo, `;`/`.`
volume, `` ` `` esce. A fine brano passa da solo al successivo.

Per aggiungere brani copia i file sulla microSD dal PC in
`/data/Music/<Album>/`: il lettore non scarica nulla dalla rete.

## Capture (analisi catture 802.11)

Il menu **Capture** lavora sui file salvati dallo sniffer in `/captures`:

- **Sfoglia**: indice dei frame in streaming (tipo, lunghezza, canale, RSSI) e
  hex dump del frame selezionato. Non carica il file in RAM; indicizza i primi
  20000 frame.
- **Converti in hc22000**: genera `<nome>.hc22000` con le righe `WPA*01`
  (PMKID) e `WPA*02` (EAPOL 4-way) per hashcat. L'ESSID viene ricavato dai
  beacon dello stesso file; le sessioni senza SSID note vengono saltate e
  conteggiate.
- **Estrai solo EAPOL**: crea `<nome>_eapol.pcap` con i soli frame EAPOL.

Durante lo sniffer l'estrazione avviene anche in tempo reale: a fine sessione
viene scritto `<nome>.hc22000` accanto al pcap.

## Strumenti BLE+ (menu BLE)

- **AirTag/FindMy**: scansione passiva delle firme Apple; con
  `ENABLE_OFFENSIVE=1` e conferma esplicita, spoof di un payload AirTag per 30 s.
- **Flipper finder**: individua Flipper e firmware derivati (nome/OUI) con
  barra RSSI e inseguimento hot/cold.
- **GATT enum**: connessione a un dispositivo (uno alla volta, timeout 25 s),
  elenco di servizi e caratteristiche con proprieta'.
- **Skimmer detect**: euristica su nomi tipo HC-05/06, RN-4x, Bluno e bridge
  seriali; segnala i sospetti con il motivo.
- **Wardriving**: CSV in `/ble` con MAC, nome, OUI, RSSI, tipo; senza GPS.
- **Cattura BLE**: 30 s in CSV + pcap linktype 251 (AA + PDU, leggibile in
  Wireshark); canale non disponibile con NimBLE 1.4.3.

## BadUSB (solo env dedicato)

Richiede TinyUSB: `python -m platformio run -e cardputer-adv-hid`. Il device
enumera come tastiera + seriale (niente mouse). Gli script vanno in `/badusb`
sulla SD (fallback LittleFS, esempi in `data/badusb`).

Sintassi supportata: `id:`/commenti, `DEFAULT_DELAY`, `DELAY`, `STRING`,
`ENTER`, `TAB`, `ESC`, `SPACE`, `BACKSPACE`, `DELETE`, `CAPSLOCK`, frecce,
`CTRL/ALT/SHIFT/GUI` con tasto, caratteri singoli, `REPEAT`.

## Hardware

| Voce | Valore |
|---|---|
| MCU | ESP32-S3FN8, 240 MHz, 320 KB SRAM |
| Flash | 8 MB (2 slot app da 2,6875 MB per OTA + LittleFS 2,5 MB) |
| Display | 1.14" 240×135 |
| Tastiera | 56 tasti (frecce: `;` `.` `,` `/`) |
| IR TX | GPIO 44 |
| microSD | CS 12, MOSI 14, SCK 40, MISO 39 |
| USB | USB-C nativo (CDC) |

## Build da sorgente

Requisiti: Python 3.9+ e PlatformIO. Su Windows:

```powershell
python -m pip install --upgrade platformio
cd "cardputer firmware"
python -m platformio pkg install
python -m platformio run                 # firmware
python -m platformio run -t buildfs      # immagine LittleFS (icone + database IR)
```

Output:

- `.pio/build/cardputer-adv/firmware.bin`
- `.pio/build/cardputer-adv/littlefs.bin`
- `.pio/build/cardputer-adv/bootloader.bin`
- `.pio/build/cardputer-adv/partitions.bin`

### Build con funzioni offensive

Solo per test autorizzati:

```powershell
python -m platformio run -e cardputer-adv-offensive
python -m platformio run -e cardputer-adv-offensive -t buildfs
```

La variante usa la stessa partizione ma include i moduli offensivi. Se la pubblichi,
mantieni gli avvisi legali e limita l'uso a dispositivi e ambienti autorizzati.
Per aggiornare anche il flasher con questa build: `flasher\build.ps1 -Offensive`
(sostituisce i binari del flasher; `flasher\build.ps1` senza flag ripristina la pubblica).

### Flag dei moduli

Ogni modulo si esclude dalla build con il proprio flag (in `platformio.ini` o in `build_flags`):

| Flag | Default | Effetto quando vale 0 |
|---|---|---|
| `ENABLE_MODULE_CHAT` | 1 | esclude `src/modules/chat/`; richiede comunque `ENABLE_MODULE_BLE=1` |
| `ENABLE_MODULE_RADAR` | 1 | esclude `src/modules/radar/` (Finder BLE, PPI, banda, CSI) |
| `ENABLE_MODULE_RADIO` | 1 | esclude `src/modules/radio/` (web radio) |
| `ENABLE_RADAR_CSI` | 1 | compila il radar ma toglie la sola voce "Presenza CSI" |

### Upload

```powershell
python -m platformio run -t upload
python -m platformio run -t uploadfs
```

Se la porta non viene rilevata, specificarla:

```powershell
python -m platformio run -t upload --upload-port COM5
```

> **Dopo ogni upload serve un ciclo di alimentazione.** La USB della Cardputer è quella *nativa* dell'ESP32-S3: qualunque reset comandato da esptool (o via registro RTC) fa ripartire il chip in **download mode**, quindi a fine flash lo schermo resta nero. Staccare e riattaccare il cavo USB avvia il firmware. Per controllare che la flash contenga davvero la build appena compilata:
>
> ```powershell
> python -m platformio run -t upload --upload-port COM5   # scrive
> python -m platformio run -t buildfs                     # solo se servono icone/IR
> ```
> e, per una verifica byte-per-byte senza riscrivere:
> ```powershell
> python -m esptool --port COM5 --chip esp32s3 verify_flash 0x10000 .pio\build\cardputer-adv-offensive\firmware.bin
> ```

In caso di problemi, tenere premuto il tasto di boot (G0) e reinserire il cavo USB.

### Aggiornamento OTA via WiFi

`partitions.csv` usa **due slot applicativi da 2,6875 MB** (`app0` a `0x10000`, `app1` a `0x2C0000`): `Update.h` scrive sempre lo slot inattivo, quindi un aggiornamento interrotto non danneggia il firmware in esecuzione. Il firmware deve restare sotto i 2,6875 MB.

**Prima installazione (una volta sola, via USB):** i dispositivi che hanno ancora il layout precedente devono essere riflash con `bootloader.bin`, `partitions.bin`, `firmware.bin` e `littlefs.bin` aggiornati (web flasher o `flasher\flash.bat`). LittleFS ora parte da `0x570000`, quindi il vecchio contenuto a `0x510000` non viene più letto: la nuova immagine LittleFS va scritta nello stesso flash USB (il web flasher lo fa automaticamente). I dati IR completi stanno sulla microSD; in LittleFS resta solo il fallback. La NVS a `0x9000` non si sposta, quindi le impostazioni restano, ma senza un flash USB completo la nuova tabella non entra (l'OTA aggiorna solo lo slot app).

Dopo il primo flash USB, gli aggiornamenti si fanno dalla Cardputer:

1. configura la rete una volta da **Impostazioni → Rete WiFi** (credenziali salvate in NVS);
2. pubblica il nuovo `flasher/bin/firmware.bin` sul ramo `main` del repository;
3. sulla Cardputer apri **Impostazioni → Aggiorna firmware**, conferma con ENTER e attendi: la schermata mostra percentuale e MB scaricati;
4. al termine il device si riavvia da solo sulla nuova build. `` ` `` annulla durante il download.

> L'URL è fisso (`raw.githubusercontent.com/.../main/flasher/bin/firmware.bin`). Il traffico è cifrato con TLS ma **il firmware non è firmato**: non c'è verifica crittografica dell'immagine, quindi pubblica solo build che hai compilato tu. Se la tabella partizioni non è quella dual-OTA la scrittura viene rifiutata e il firmware attuale resta intatto.

## Flash pronto all'uso (senza toolchain)

La cartella `flasher/` contiene:

- `flash.ps1` / `flash.bat`: installa `esptool` se manca e scrive i binari precompilati.
- `bin/`: bootloader, partizioni, firmware e LittleFS pronti.
- `web/`: flasher browser **ESP Web Tools** (Chrome/Edge desktop).

La confezione attuale include la build **offensiva** (`ENABLE_OFFENSIVE=1`).
Esegui `flasher\build.ps1` per rigenerare e pubblicare la variante pubblica.

Uso rapido:

```powershell
cd flasher
.\flash.bat              # rileva la porta automaticamente
.\flash.bat -Port COM5    # porta esplicita
.\flash.bat -Erase        # cancella tutta la flash prima di scrivere
```

Per il flasher web: apri un server locale nella cartella `flasher/web` e visita `http://localhost:8000`.

```powershell
cd flasher\web
python -m http.server 8000
```

Poi collega la Cardputer via USB e premi **Installa firmware**. Dettagli in `flasher/README.md`.

## Comandi da tastiera

| Tasto | Funzione |
|---|---|
| `;` / `.` | Su / giù (nei menu a carosello scorrono anche le card) |
| `,` / `/` | Sinistra / destra (carosello, griglia, giochi e FPS) |
| ENTER | Seleziona / conferma / spara / fai volare Flappy |
| `` ` `` (ESC fisico) | Indietro / esci dal gioco |
| SPAZIO | Drop Tetris, lancio Breakout, sparo Doom, volo Flappy |
| `F` | Aggiungi/rimuovi il telecomando dai preferiti (menu comandi IR) |
| `P` `M` `=`/`+` `-` `C` `X` | Dentro un telecomando: Power, Mute, Volume +, Volume −, Canale +, Canale − |
| Frecce | Ripeti la sequenza in Simon |
| `w` `a` `s` `d` | Movimento alternativo in Doom Lite e Pac-Man |
| `H` / `U` | Scacchi: storico delle mosse / annulla l'ultima coppia di mosse |
| `W` `A` `S` `D` | Minecraft 3D: avanti, sinistra, indietro, destra |
| Frecce | Minecraft 3D: guarda in alto/basso e gira |
| ENTER / `B` | Minecraft 3D: posa il blocco puntato |
| `1`-`4` | Minecraft 3D: scegli erba, pietra, legno o sabbia |

## Struttura del progetto

```
cardputer firmware/
├── platformio.ini
├── partitions.csv
├── include/                  # header core
├── src/
│   ├── main.cpp
│   ├── core/                 # display, menu, navigazione, UI
│   ├── utils/                # storage, configurazione, rete, input testuale, OTA
│   └── modules/
│       ├── ble/              # scanner + spam (payload separati)
│       ├── chat/             # chat BLE broadcast
│       ├── wifi/             # scanner + test sicurezza
│       ├── radar/            # finder BLE, PPI, banda 2.4 GHz, presenza CSI
│       ├── radio/            # web radio MP3 via ESP32-audioI2S
│       ├── ir/               # telecomandi, preferiti, scanner, TV-B-Gone, jammer
│       ├── games/            # Tetris, Breakout, Pac-Man, Doom, Snake, Pong, 2048, Flappy, Simon, Minesweeper, Connect 4, Scacchi, Minecraft
│       ├── sd/               # file browser, screenshot, backup
│       └── settings/         # impostazioni e info
├── data/
│   ├── icons/                # icone BMP 32x32
│   └── ir/<marca>/           # 309 file .ir, 38 cartelle
├── flasher/                  # script + binari + flasher web
└── test/                     # predisposto per test host
```

## Configurazione

Le impostazioni sono salvate in NVS nel namespace `cardputer-fw`:

- luminosità (10–255), rotazione (0–3);
- maschera moduli attivi (runtime);
- nickname Chat BLE (`chat_nick`, default `CPxxxx` dal MAC efuse, max 6 caratteri), destinatario predefinito (`chat_to`, max 6 caratteri) e notifiche di presenza (`chat_notify`, default attive);
- durata spam BLE, intervallo advertising, ripetizioni IR, ritardo TV-B-Gone;
- spegnimento automatico in secondi (`sleep_timeout_sec`: 0 = disattivato, 30, 60, 120, 300, 600, 900, 1800), default 120.

Le credenziali Wi-Fi non stanno in `config.json`: sono salvate nel namespace NVS `cpfw-net` dal solo `utils/WifiSetup.cpp`, e si gestiscono da **Impostazioni → Rete WiFi**. Si cancellano con "Dimentica rete". Restano in chiaro nella NVS: è l'unico modo per riconnettersi senza reinserire la password a ogni avvio.

Export/import: **Impostazioni → Esporta/Importa config** (`/config.json`). Il JSON non contiene credenziali di rete.

## Formato database IR

I file `.ir` seguono il formato Flipper Zero:

```
Filetype: IR signals file
Version: 1
#
name: Power
type: parsed
protocol: Samsung32
address: 07 00 00 00
command: 02 00 00 00
```

Protocolli parsed supportati: `NEC`, `NECext`, `Samsung32`, `LG`, `Sony`/`SIRC12/15/20`, `RC5`, `RC5X`, `RC6`, `JVC`, `Kaseikyo` (Panasonic) e `RCA`. I comandi `type: raw` con `frequency` e `data` in microsecondi sono inviati con `sendRaw`. I file sono letti da LittleFS e, se assenti, da `/sd/ir/...`. I comandi con protocolli non riconosciuti sono marcati `[n/d]`; dettagli e provenienza sono in `data/ir/SOURCES.txt`. LittleFS è dimensionata a 2,5 MB (il database IR completo sta sulla SD) e i nomi dei file devono restare entro 32 caratteri.

## Limiti noti

- I payload BLE sono esempi: Apple e Fast Pair cambiano identificativi nel tempo; aggiorna `src/modules/ble/BlePayloads.h` per i dispositivi più recenti.
- Gli ID Fast Pair/Samsung inclusi sono dimostrativi e possono non generare popup su tutti i telefoni.
- Il database IR non contiene codici TV dedicati per Skyworth, OnePlus e Realme: usa la cartella `Universale`. ASUS, Huawei, Majestic, Trevi e Inno-Hit hanno solo codici parziali o per altri dispositivi.
- Il modulo IR dispone solo del trasmettitore: `ENABLE_IR_LEARN=1` richiede un ricevitore esterno e codice dedicato.
- Deauth è limitato a 60 secondi per build e va usato solo su reti proprie.
- Rispetto alla suite Bruce, non sono ancora incluse **WireGuard**, **SSH**, **Responder**, **Brucegotchi**, **WiFi Pass Recovery**, **Bad BLE** e **BLE Keyboard**: richiedono librerie aggiuntive (WireGuard, LibSSH), stack HID BLE non presente in NimBLE 1.4.3 o non sono state portate in questa build. Le funzioni presenti sono comunque compilate solo con `ENABLE_OFFENSIVE=1` e dietro avviso legale.
- Evil Portal non salva nulla su disco; le credenziali restano in RAM, sono mostrate solo come conteggio e vengono cancellate all'uscita.
- Doom Lite è un raycaster con pareti texturizzate a mattoni, illuminazione per distanza e lato, pavimento in prospettiva, nemici animati e suoni; 3 settori con punteggio e record su SD.
- Nessuna PSRAM: il framebuffer e le risorse sono dimensionati per la SRAM disponibile.
- Radar: la radio è una sola, quindi Wi-Fi e BLE non possono ascoltare insieme. La vista banda alterna le due finestre (TDM) e mostra il riparto del tempo; durante la finestra BLE il ricevitore promiscuo Wi-Fi è spento.
- Radar: NimBLE non espone il canale di ricezione di un advertising, quindi l'attività dei canali BLE 37/38/39 è **stimata** dal rate aggregato (ogni advertiser ripete lo stesso PDU sui tre canali); i canali Wi-Fi sono invece misurati davvero, uno per uno.
- Radar: il "single target" del progetto originale ricava anche un bearing con IMU e schermatura del corpo. Qui non c'è bussola: `WARMER`/`COLDER` indicano solo la variazione di distanza stimata, non la direzione.
- Radar CSI (`ENABLE_RADAR_CSI`): le API `esp_wifi_set_csi_rx_cb/_config/_set_csi` esistono su ESP32-S3 in arduino-esp32 2.0.16 e `CONFIG_ESP32_WIFI_CSI_ENABLED=1` nella sdkconfig precompilata, ma senza un access point che generi traffico arrivano solo i beacon degli AP vicini (10–30 frame/s). La sensibilità è quindi molto inferiore al progetto di riferimento (290–320 pkt/s iniettati). Va verificata su hardware e va ricalibrata a ogni cambio canale.
- Web Radio: solo stream **HTTP in MP3/AAC** (niente HTTPS: il decoder non ha un client TLS e la RAM è contata) e una stazione alla volta. Durante l'ascolto il bus I2S è del decoder, quindi i beep del radar non suonano; il decoder consuma ~40 KB di heap, quindi conviene non ascoltare con radar/BLE attivi insieme. Se una stazione cambia URL va aggiornata la tabella `kStations` in `src/modules/radio/RadioMenu.cpp`.
- Chat BLE: i messaggi sono offuscati con AES-128-CBC ma la chiave deriva dai nickname pubblici, quindi non è una cifratura end-to-end robusta: chi conosce mittente e destinatario può decifrare. Con le notifiche attive il nickname viene annunciato via BLE e quindi è visibile a chi ascolta; disattivale per la modalità stealth. La verifica di unicità del nickname funziona solo con gli altri dispositivi che hanno la Chat aperta. Funziona solo tra dispositivi compatibili con il protocollo v2 e non garantisce la consegna se il destinatario è fuori portata. L'ingresso in Chat forza l'indirizzo pubblico, quindi non eredita il MAC random del BLE spam.
- OTA: il firmware ? firmato ECDSA P-256 e verificato sul device (manifest, SHA-256 e firma). La chiave privata resta fuori dal repository; chi pu? scrivere su `main` senza la chiave non pu? distribuire una build valida. Richiede il layout dual-OTA: la prima volta serve un flash USB della nuova tabella partizioni. Il download consuma heap per il client TLS: su device con poca memoria libera pu? fallire senza danni.
- Il progetto è compilato e verificato a livello di build; il collaudo su hardware reale è a carico dell'utente.

## Licenza

Il codice del firmware è distribuito con licenza **GNU Affero General Public
License v3.0** (AGPL-3.0, vedi `LICENSE`). Il progetto include funzioni e parti
di codice adattate da [Bruce](https://github.com/pr3y/Bruce), anch'esso sotto
AGPL-3.0: chi ridistribuisce o rende disponibile via rete una versione modificata
deve pubblicare il codice sorgente corrispondente. Il database IR proviene da
Flipper-IRDB ed è rilasciato sotto **CC0 1.0**; l'attribuzione è riportata in
`data/ir/SOURCES.txt`. Le librerie di terze parti mantengono le rispettive
licenze.

Il componente BitChat (`firmware/components/orbit_bitchat`) usa TweetNaCl
(public domain, D. J. Bernstein et al.) e puff (Mark Adler, licenza zlib); i
notice sono in `third_party/` del componente. Il protocollo è quello di
[permissionlesstech/bitchat](https://github.com/permissionlesstech/bitchat)
(iOS Unlicense, Android GPL-3.0).

## Crediti

M5Stack M5Cardputer/M5Unified/M5GFX, h2zero NimBLE-Arduino, crankyoldgit IRremoteESP8266, ESPAsyncWebServer/AsyncTCP (esphome), bblanchon ArduinoJson, Espressif ESP-IDF/Arduino core. Funzioni e parti di codice WiFi adattate da [Bruce](https://github.com/pr3y/Bruce) (AGPL-3.0), in particolare beacon spam e frame 802.11. Database IR: Flipper-IRDB di Lucaslhm, licenza CC0 1.0; dettagli in `data/ir/SOURCES.txt`. Ispirazione per le funzioni IR (ricerca per nome, tasti rapidi, preferiti): [Ultimate-Remote di geo-tp](https://github.com/geo-tp/Ultimate-Remote), progetto separato per Cardputer; qui il codice è indipendente. Rispetta le rispettive licenze.

Uso previsto: studio, prototipazione e test di sicurezza su dispositivi propri.
