# A894DSP per mgu-store (iDrive 7)

Contenuto, pensato per essere copiato in un fork di
[cauliflowermossgrape/idrive7-apps](https://github.com/cauliflowermossgrape/idrive7-apps) (licenza MIT):

| Percorso | Cosa e' |
|---|---|
| `apps/a894dsp/` | l'app (`app.json` + `main.js`), usa il kit di idrive7-apps |
| `native/a894dsp-bridge/prebuilt/a894dsp-bridge` | tool nativo statico x86-64: possiede il dongle Bluetooth e offre il socket `/run/a894dsp/dsp.sock` |
| `native/a894dsp-bridge/src/` | sorgente del ponte (BTstack + libusb) |
| `mgu-repo.json` | quello di idrive7-apps con in piu' il tool `a894dsp-bridge`, e `exclude` per mostrare nello Store solo A894DSP (restano i tool richiesti: renderer e controller gate) |
| `dev/mock_bridge.js` | finto ponte/DSP per provare l'app senza hardware |

## Installazione
1. Fai un fork di `idrive7-apps` sul tuo account GitHub.
2. Copia nel fork `apps/a894dsp`, `native/a894dsp-bridge` e sostituisci `mgu-repo.json`. Commit e push.
3. Sulla head unit, in mgu-store: Impostazioni > Aggiungi sorgente > GitHub `<tuo-utente>/idrive7-apps` (branch `main`).
4. Installa **A894DSP**: lo Store installa anche il ponte, il renderer e il controller gate (quest'ultimo agisce al riavvio).
5. Collega il dongle Bluetooth (CSR8510), riavvia la head unit, apri l'app. Stato in alto a destra:
   `Bridge not running` > `Looking for A894DSP` > `Reading` > `Connected`.

## Uso
- **Read** legge lo stato dal DSP. I pulsanti del volume sono attivi solo dopo la lettura, cosi' non parti da un livello sconosciuto.
- **Vol -/+**: 1 dB per volta (sul layout a schermo intero anche -5/+5 a tocco). Volume generale -96..0 dB.
- **Source** passa all'ingresso successivo (Analog, Bluetooth, Coaxial, Optical, Auto).

## Non verificato (e' tutto da provare sull'auto)
- Il protocollo e' stato letto dall'app Android: scrittura volume (cmd 18, dB interi), lettura (cmd 23, dB x 10) e sorgente (cmd 35) vanno confermati su un DSP reale. Prova con volume basso.
- Il DSP accetta probabilmente una sola connessione: chiudi l'app sul telefono.
- Non so come lo Store nomina l'unita' systemd del ponte, ne' se l'utente dell'app puo' aprire il socket (il socket e' 0660, gruppo `{app_gid}`). Se l'app dice `Bridge not running` con il dongle inserito, controlla `ls -l /run/a894dsp/` e `ps | grep a894dsp`.
- Se il ponte non trova un controller per ~20 s esce con codice 2 e viene riavviato dal servizio.
- Solo iDrive 7. Il build dell'app avviene sulla head unit (Python 3.12 e SDK BMW li mette lo Store); qui ho potuto solo provare l'anteprima offline del kit.
