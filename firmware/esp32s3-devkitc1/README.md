# Prebuilt Firmware — ESP32-S3-DevKitC-1

Ready-to-flash **DigiBridge** firmware images compiled with **ESP-IDF v6.1** for **ESP32-S3-DevKitC-1** (8 MB or 16 MB flash, 8 MB Octal PSRAM — e.g. N8R8 / N16R8) with **TCI v1.9 + Icom LAN (RS-BA1) + Elecraft K3 CAT + LAN Web UI** enabled.

> **Do not flash this image onto an ESP32-S3-USB-OTG board** — the USB-OTG board requires its own GPIO VBUS/mux build (`config/sdkconfig.otg`).

## Files

| File | Flash Offset | Purpose |
| --- | --- | --- |
| `digibridge-devkitc1-merged.bin` | `0x0` | **All-in-one factory image** (bootloader + partition table + OTA data + app). Use for first-time flashing. |
| `digibridge.bin` | `0x10000` | **App-only image**. Use for firmware updates without overwriting saved NVS settings (Wi-Fi, audio, auth, protocol/rig). |
| `bootloader.bin` | `0x0` | ESP-IDF v6.1 2nd-stage bootloader (`DIO`, `80 MHz`, `8 MB`). |
| `partition-table.bin` | `0x8000` | Custom OTA partition table (`partitions.csv`). |
| `ota_data_initial.bin` | `0xe000` | Initial OTA boot selector. |
| `SHA256SUMS.txt` | — | SHA-256 checksums for all `.bin` files. |

## Option 1: Flash from a Browser (No Software Install)

1. Connect the **USB-UART** port of your ESP32-S3-DevKitC-1 to your PC.
2. Open [Espressif ESP Tool Web Flasher](https://espressif.github.io/esptool-js/) in Chrome or Edge.
3. Click **Connect**, select the board's COM / serial port (`115200` baud).
4. Set **Flash Address** to `0x0`, choose **`digibridge-devkitc1-merged.bin`**, and click **Program**.
   - *(To update an already-configured board without erasing NVS, use address `0x10000` with **`digibridge.bin`** instead.)*
5. Click **Reset** (or press the board's `RST` button) and open a serial terminal at **115200 8N1**.

## Option 2: Flash with `esptool` (Windows / macOS / Linux)

Install `esptool` once (`pip install esptool`), then replace `COM56` with your serial port (`/dev/ttyUSB0` on Linux, `/dev/cu.usbserial-*` on macOS):

### First-Time Flash (Single Merged Image)

```bash
esptool --chip esp32s3 -p COM56 -b 460800 --before default-reset --after hard-reset write-flash --flash-mode dio --flash-freq 80m --flash-size 8MB 0x0 digibridge-devkitc1-merged.bin
```

### Firmware Update Only (Preserves NVS Wi-Fi / Audio / Auth Settings)

```bash
esptool --chip esp32s3 -p COM56 -b 460800 --before default-reset --after hard-reset write-flash --flash-mode dio --flash-freq 80m --flash-size 8MB 0x10000 digibridge.bin
```

### First-Time Flash Using Individual Binaries

```bash
esptool --chip esp32s3 -p COM56 -b 460800 --before default-reset --after hard-reset write-flash --flash-mode dio --flash-freq 80m --flash-size 8MB 0x0 bootloader.bin 0x8000 partition-table.bin 0xe000 ota_data_initial.bin 0x10000 digibridge.bin
```

## After Flashing

1. Open a serial terminal on the board's **USB-UART** port at **115200 baud, 8N1** (e.g., PuTTY, Tera Term, Arduino Serial Monitor, `screen`, or `minicom`).
2. Connect the **DigiRig Mobile** to the ESP32-S3 **native USB** port (with 5 V VBUS supplied via the DevKitC-1 USB-OTG jumper or external 5 V).
3. On first boot, enter your **Wi-Fi SSID** and **password** when prompted (password is not echoed; saved to NVS).
4. Once at the `>` prompt, run:
   - `icom auth` — change the default Icom LAN credentials (`digibridge` / `digibridge`).
   - `web auth` — set a username/password to unlock the LAN Web UI (`http://<ip>/`).
   - `status` — verify IP address, protocol (`icom` by default; use `proto tci` or `proto both` to enable TCI), rig (`K3`), and USB audio/CAT connection.
