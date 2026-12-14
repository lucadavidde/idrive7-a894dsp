# A894DSP per mgu-store

App per head unit **BMW iDrive 7** che controlla il DSP **Axton A894DSP** via Bluetooth LE, installabile da [mgu-store](https://github.com/robertnisipeanu/mgu-store).

> **Stato: sperimentale, non ancora provato su un'auto reale.** L'app e' stata provata solo in anteprima offline contro un finto DSP. Il protocollo e' stato ricavato leggendo l'app Android del produttore e non e' stato confermato su un dispositivo. Progetto non ufficiale: non e' affiliato ad Axton ne' a BMW.

## Cosa fa (versione 0.1.0)
- Mostra lo stato: `Bridge not running`, `Looking for A894DSP`, `Reading`, `Connected`.
- Legge e regola il **volume generale** (da -96 a 0 dB, passi da 1 dB).
- Cambia **ingresso**: Analog, Bluetooth, Coaxial, Optical, Auto.
- I pulsanti del volume si attivano solo dopo una lettura dal DSP (tasto **Read**), per non partire da un livello sconosciuto.

Non c'e' ancora nulla su EQ, crossover, ritardi, routing, preferiti, bassi e acuti: queste tarature restano all'app del produttore sul telefono.

## Come funziona
```
app (JavaScript, utente non privilegiato)
   |  socket Unix  /run/a894dsp/dsp.sock  (testo: TX <hex> / RX <hex> / READY ...)
a894dsp-bridge (servizio root, binario statico)
   |  libusb + BTstack, HCI diretto su /dev/bus/usb
dongle Bluetooth USB  --BLE (FFE0/FFE1)-->  Axton A894DSP
```
Il kernel della head unit non ha uno stack Bluetooth utilizzabile (nessun `btusb`/BlueZ, moduli firmati), quindi il dongle viene pilotato da userspace.

## Requisiti
- BMW iDrive 7 con mgu-store installato e accesso SSH root per le verifiche.
- Un dongle Bluetooth USB con chip **CSR8510 A10** (ID USB `0a12:0001`), che funziona senza firmware. Verifica l'ID con `lsusb` su un PC prima di montarlo. I dongle Realtek richiedono un firmware che il ponte non carica.
- Il DSP accetta probabilmente una sola connessione: chiudi l'app del produttore sul telefono.

## Installazione
1. In mgu-store sulla head unit: Impostazioni > Aggiungi sorgente > GitHub, e inserisci questo repository (branch `main`).
2. Installa **A894DSP**. Lo Store installa anche i tool richiesti (`a894dsp-bridge`, `idrive7-renderd`, `mgu-inputgate`).
3. Collega il dongle a una porta USB e riavvia la head unit.
4. Apri l'app, premi **Read** e regola.

## Struttura del repository
| Percorso | Contenuto |
|---|---|
| `apps/a894dsp/` | l'app (`app.json`, `main.js`) |
| `native/a894dsp-bridge/prebuilt/` | binario statico x86-64 del ponte |
| `native/a894dsp-bridge/src/` | sorgente del ponte |
| `native/a894dsp-bridge/build.sh` | ricompila il ponte (BTstack + libusb statica) |
| `native/a894dsp-bridge/THIRD_PARTY_NOTICES.md` | licenze di BTstack e libusb |
| `kit/`, `third_party/`, `deploy/`, `docs/` | kit di [idrive7-apps](https://github.com/cauliflowermossgrape/idrive7-apps) (MIT) |
| `mgu-repo.json` | manifest dello Store; esclude le altre app del kit |

## Protocollo del DSP (da verificare)
Servizio BLE `FFE0`, characteristic `FFE1` (scrittura e notifiche). Frame di invio da 9 byte: `AA ch cmd seg v3 v2 v1 v0 BB`, valore a 32 bit big-endian, nessun checksum. Risposte da 8 byte con valore a 16 bit little-endian.

| Funzione | Comando |
|---|---|
| Lettura stato completo | 11 (risposte, l'ultima e' il 19) |
| Volume generale, scrittura | 18 (dB interi) |
| Volume generale, lettura | 23 (dB x 10) |
| Ingresso | 35 (0 analog, 1 Bluetooth, 2 coaxial, 3 optical, 4 auto) |

Il ponte accetta `TX <hex>` su socket o su stdin e risponde con `READY`, `DISCONNECTED`, `RX <hex>` o `ERR <testo>`. Per provare l'app senza hardware: `dev/mock_bridge.js` (variabile `A894DSP_SOCKET`).

## Risoluzione dei problemi
- **`Bridge not running`**: il servizio non e' attivo o l'app non puo' aprire il socket. Controlla `ls -l /run/a894dsp/` e `ps | grep a894dsp`.
- **`Looking for A894DSP`**: il ponte e' attivo ma il DSP non e' stato trovato. Spegni il Bluetooth del telefono o chiudi l'app del produttore, controlla l'alimentazione del DSP e il dongle (`dmesg | tail`).
- **Il ponte si riavvia ogni ~20 secondi**: non trova un controller Bluetooth (dongle assente, scollegato o con ID diverso da `0a12:0001`).

## Sicurezza
Il volume e l'ingresso modificano l'audio reale dell'auto. Prova con volume basso e a veicolo fermo.

## Licenze
- Kit e app (`apps/`, `kit/`, ...): MIT, dal progetto idrive7-apps; vedi `LICENSE`.
- `a894dsp-bridge` incorpora **BTstack** (BlueKitchen, uso personale e non commerciale) e **libusb** (LGPL-2.1). Dettagli in `native/a894dsp-bridge/THIRD_PARTY_NOTICES.md`. Questo repository e' pensato per uso personale.
