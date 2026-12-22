# EPD037A02 / JD7601 ESP32-C3 photo frame

## v0.4 — Wi-Fi photo upload

The v0.3 hardware test displayed all six color bars on the user's physical panel. v0.4 keeps the same 2 MHz SPI settings, pin mapping and vendor refresh sequence, and adds browser-side six-color conversion and repeatable photo upload. The new photo firmware still requires physical validation.

1. Download the v0.4-photo artifact from the successful GitHub Actions run and extract the factory BIN.
2. Flash the merged image at 0x0 on the **ESP32-C3 connected to the OSPTEK panel**:
   `esptool --chip esp32c3 --port /dev/cu.usbmodem21101 --baud 460800 write-flash 0x0 ~/Downloads/EPD037A02_C3_v0.4-photo.factory.bin`
3. Connect phone or Mac to Wi-Fi **EPD-Photo**, password **EPDphoto2026**. It is a local-only AP without internet.
4. Open **http://192.168.4.1/**. Choose a JPG or PNG, select crop/contain and rotation, preview, then upload.
5. Keep power on until refresh finishes. If the software warns that BUSY was not observed, inspect the actual screen; if there is a timeout, inspect wiring and reboot manually. No automatic refresh retries.

The page converts images to a 720×480 raw stream with 4-bit palette codes (black=0, white=1, yellow=2, red=3, blue=5, green=6). The browser does the processing, and only 172800 bytes are sent to the device, stored in a dedicated scratch flash partition. A validated upload triggers a single refresh followed by panel sleep. A new upload wakes the panel again. Orientation and approximate preview colors may need tuning against the real panel. Wi-Fi AP is kept active while the panel sleeps; there is no NAS integration yet.

The prior working firmware is preserved in commit 8cb7115c6027a6274899d9ca64a468d1710b2580 and [its build run](https://github.com/jiangbryan/EPD037A02-C3/actions/runs/50801979297).

| Panel | ESP32-C3 GPIO |
|---|---|
| BUSY | 5 |
| CS | 7 |
| DC | 10 |
| RST | 3 |
| SDA / MOSI | 6 |
| CLK | 4 |
| 3V3 | 3.3 V |
| GND | GND |

Verify pin labels and supply before powering. Disconnect USB before changing wiring. If a BUSY timeout, reboot, heating, or no screen response occurs, disconnect power and inspect the log rather than repeating refreshes. Do not flash the Huawei panel board with this firmware, or use the vendor ESP32-S3 firmware on the C3.

Driver adapted from OSPTEK 鱼鹰光电, original repository: https://gitee.com/osptek/display-epd-3.7inch-480x720 . Vendor sample code and materials are CC BY 4.0 (https://creativecommons.org/licenses/by/4.0/). Changes: ESP32-C3 pin mapping, bounded BUSY waits, single refresh, serial diagnostics, streamed frame loading, and repeatable wake/sleep.
