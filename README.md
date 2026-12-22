# EPD037A02 / JD7601 ESP32-C3 photo frame

## v0.5 — guarded Wi-Fi photo upload

The v0.3 hardware test displayed all six color bars on the user's physical panel. The v0.4.1 bare-board diagnostic verified AP association and DHCP at a runtime 5 dBm limit. v0.5 combines these paths without running Wi-Fi and panel refresh together. The integrated photo firmware requires hardware validation.

1. Download the v0.5-photo artifact from the successful GitHub Actions run and extract the factory BIN.
2. Flash the merged image at 0x0 on the ESP32-C3 connected to the OSPTEK panel:
   `esptool --chip esp32c3 --port /dev/cu.usbmodem21101 --baud 460800 write-flash 0x0 ~/Downloads/EPD037A02_C3_v0.5-photo.factory.bin`
3. Open the serial terminal at 115200. Wait for WAIT_W; press `w` once to start the AP (or `q` to cancel before the panel refresh).
4. Connect phone or Mac to **EPD-Photo**, password **EPDphoto2026**. Open **http://192.168.4.1/**. Select a JPG or PNG; choose orientation and crop, preview, then upload.
5. Upload acceptance means the 172800-byte packed image has been stored, not that the display has changed. Wi-Fi and HTTP stop automatically, then the firmware refreshes the screen and requests panel sleep. Wi-Fi disconnection is expected. Check the serial log and the actual screen; keep power on unless abnormal heating occurs.
6. Restart and press `w` for another photo. No automatic retries or automatic Wi-Fi restart. AP timeout: 300 s.

The browser converts the image into a 720×480 scan stream, with 4-bit palette codes (black=0, white=1, yellow=2, red=3, blue=5, green=6). Only 172800 bytes are sent, checked and stored in a dedicated scratch flash partition. Orientation and approximate preview colors may require physical tuning. NAS integration is not implemented.

The firmware preserves the validated event-task and main-task stack settings and reduced Wi-Fi transmit power. It checks die temperature before Wi-Fi, while Wi-Fi is active, and before entering panel refresh. If sensor readings fail, the die reaches 65°C, rises 20°C from the start of the test, or AP times out, Wi-Fi is stopped and a new refresh is not started. During an already-running panel refresh it can only warn; this software does not detect all electrical faults or external component temperatures. Disconnect USB immediately if any component becomes unusually hot. The panel and RF have been tested separately, not yet together in the integrated firmware.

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
