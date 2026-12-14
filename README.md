# A894DSP for mgu-store

An app for **BMW iDrive 7** head units that controls the **Axton A894DSP** over Bluetooth LE, installable from [mgu-store](https://github.com/robertnisipeanu/mgu-store).

Italian version: [README.it.md](README.it.md)

> **Status: experimental, not yet tested in a real car.** The app has only been tried in an offline preview against a fake DSP. The protocol was derived by reading the manufacturer's Android app and has not been confirmed on a device. Unofficial project: not affiliated with Axton or BMW.

## What it does (version 0.1.0)
- Shows the link state: `Bridge not running`, `Looking for A894DSP`, `Reading`, `Connected`.
- Reads and sets the **master volume** (-96 to 0 dB, 1 dB steps).
- Switches the **input**: Analog, Bluetooth, Coaxial, Optical, Auto.
- The volume buttons only become active after a read from the DSP (**Read** button), so the volume never starts from an unknown level.

There is nothing yet for EQ, crossover, delay, routing, favorites, bass and treble. Those adjustments stay with the manufacturer's phone app.

## How it works
```
app (JavaScript, unprivileged user)
   |  Unix socket  /run/a894dsp/dsp.sock  (text: TX <hex> / RX <hex> / READY ...)
a894dsp-bridge (root service, static binary)
   |  libusb + BTstack, raw HCI over /dev/bus/usb
USB Bluetooth dongle  --BLE (FFE0/FFE1)-->  Axton A894DSP
```
The head unit's kernel has no usable Bluetooth stack (no `btusb`/BlueZ, signed modules only), so the dongle is driven from userspace.

## Requirements
- BMW iDrive 7 with mgu-store installed, and SSH root access for checks.
- A USB Bluetooth dongle with a **CSR8510 A10** chip (USB ID `0a12:0001`), which works without firmware. Check the ID with `lsusb` on a PC before fitting it. Realtek dongles need a firmware file that the bridge does not load.
- The DSP probably accepts a single connection: close the manufacturer's app on your phone.

## Installation
1. In mgu-store on the head unit: Settings > Add source > GitHub, and enter this repository (branch `main`).
2. Install **A894DSP**. The Store also installs the required tools (`a894dsp-bridge`, `idrive7-renderd`, `mgu-inputgate`).
3. Plug the dongle into a USB port and restart the head unit.
4. Open the app, press **Read**, and adjust.

## Repository layout
| Path | Contents |
|---|---|
| `apps/a894dsp/` | the app (`app.json`, `main.js`) |
| `native/a894dsp-bridge/prebuilt/` | static x86-64 binary of the bridge |
| `native/a894dsp-bridge/src/` | bridge source |
| `native/a894dsp-bridge/build.sh` | rebuilds the bridge (BTstack + static libusb) |
| `native/a894dsp-bridge/THIRD_PARTY_NOTICES.md` | BTstack and libusb licenses |
| `kit/`, `third_party/`, `deploy/`, `docs/` | the kit from [idrive7-apps](https://github.com/cauliflowermossgrape/idrive7-apps) (MIT) |
| `mgu-repo.json` | Store manifest; excludes the kit's other apps |

## DSP protocol (to be verified)
BLE service `FFE0`, characteristic `FFE1` (write and notify). Outgoing frames are 9 bytes: `AA ch cmd seg v3 v2 v1 v0 BB`, 32-bit big-endian value, no checksum. Replies are 8 bytes with a 16-bit little-endian value.

| Function | Command |
|---|---|
| Read full state | 11 (replies; the last one is 19) |
| Master volume, write | 18 (whole dB) |
| Master volume, read | 23 (dB x 10) |
| Input | 35 (0 analog, 1 Bluetooth, 2 coaxial, 3 optical, 4 auto) |

The bridge accepts `TX <hex>` on its socket or on stdin and answers with `READY`, `DISCONNECTED`, `RX <hex>` or `ERR <text>`. To try the app without hardware, use `dev/mock_bridge.js` (environment variable `A894DSP_SOCKET`).

## Troubleshooting
- **`Bridge not running`**: the service is not active, or the app cannot open the socket. Check `ls -l /run/a894dsp/` and `ps | grep a894dsp`.
- **`Looking for A894DSP`**: the bridge is up but the DSP was not found. Turn off Bluetooth on your phone or close the manufacturer's app, check the DSP's power, and check the dongle (`dmesg | tail`).
- **The bridge restarts every ~20 seconds**: it finds no Bluetooth controller (dongle missing, unplugged, or with a USB ID other than `0a12:0001`).

## Safety
Volume and input changes affect the car's real audio. Try with a low volume and with the vehicle stationary.

## Licenses
- Kit and app (`apps/`, `kit/`, ...): MIT, from the idrive7-apps project; see `LICENSE`.
- `a894dsp-bridge` embeds **BTstack** (BlueKitchen, personal and non-commercial use only) and **libusb** (LGPL-2.1). Details in `native/a894dsp-bridge/THIRD_PARTY_NOTICES.md`. This repository is intended for personal use.
