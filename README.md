# EPD037A02 / JD7601 ESP32-C3 bring-up

v0.3 is a one-shot full hardware test, built with ESP-IDF v5.4.3. It prints a 15-second countdown, checks reset/BUSY, sends six color bars in one update, powers down and sleeps the panel, then continues printing results. A timeout halts subsequent steps. No automatic refresh retry. A successful command sequence does not prove the screen actually displayed an image.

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

Verify pin labels and supply before powering. Disconnect USB before changing wiring. If a BUSY timeout, reboot, heating, or no screen response occurs, disconnect power and inspect the log rather than repeating refreshes.

The factory image `EPD037A02_C3_v0.3-fulltest.factory.bin` from GitHub Actions is flashed at 0x0 on an ESP32-C3, then monitored over native USB Serial/JTAG at 115200. Do not use the ESP32-S3 vendor binary.

Driver adapted from OSPTEK 鱼鹰光电, original repository: https://gitee.com/osptek/display-epd-3.7inch-480x720 . Vendor sample code and materials are CC BY 4.0 (https://creativecommons.org/licenses/by/4.0/). Changes: ESP32-C3 pin mapping, bounded BUSY waits, single refresh, and serial diagnostics. The board is still awaiting physical validation.
