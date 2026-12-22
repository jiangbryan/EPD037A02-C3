# EPD037A02 ESP32-C3 photo frame

## v0.7-official — vendor-reference image conversion and repeat uploads

Reference: OSPTEK EPD037A02 official sample `epd_e6_720x480_display_image.py` from https://gitee.com/osptek/display-epd-3.7inch-480x720 (CC BY 4.0). The panel scan stream is 720×480 and the physical portrait orientation is 480×720.

- Default browser mode: vendor RGB palette, Lanczos3 resampling, standard Floyd–Steinberg error diffusion.
- Vendor no-dither mode reproduces the sample's chosen mode at the algorithm/parameter level.
- Browser conversion is a port, not guaranteed byte-identical to the reference Pillow library. The companion `tools/official_convert.py` invokes Pillow's own Lanczos and fixed-palette quantization sequence and emits an exact-format E6 frame. For reference comparisons, use that converter. Its photo mode selects the vendor's documented Floyd–Steinberg option; `--mode none` matches the vendor's default choice. Pillow version and image decoding may affect output.
- v0.6 natural blue-noise and classic modes remain available for comparison. No additional enhancements are applied in vendor modes.
- Open the Wi-Fi AP once with serial `w`. After upload, RF and HTTP stop before refresh. After the panel refresh/sleep sequence succeeds (including a BUSY-unconfirmed warning), the firmware waits 5 seconds and checks temperature before reopening the AP. Reconnect the phone if needed. The browser can select and send another image without resetting the ESP32. Driver errors, thermal guard, or network restart failures stop the process. `q` cancels AP activity or reopening.
- 30 minutes of inactivity (page open, user changes and uploads count; background status polls do not). The original absolute and session-relative die-temperature limits remain active; this is not external-component protection. The reboot-free flow needs physical testing. One current frame is stored in scratch flash; no batch storage or NAS yet.

### Flash and use
Download the successful v0.7-official artifact, extract factory BIN, then flash at 0x0:
```sh
esptool --chip esp32c3 --port /dev/cu.usbmodem21101 --baud 460800 write-flash 0x0 ~/Downloads/EPD037A02_C3_v0.7-official.factory.bin
```
Open serial at 115200, wait for WAIT_W and press w, connect to **EPD-Photo** (password **EPDphoto2026**), and visit http://192.168.4.1/. Select a photo, choose algorithm and upload. For repeat uploads, wait until AP reopens and previous result appears, then select the next photo. If any component becomes unusually hot, disconnect USB. Do not flash this on the Huawei screen.

### Exact Pillow comparison on Mac/PC
Install Pillow in a virtual environment if needed, then:
```sh
python official_convert.py photo.jpg --mode photo --output epd_official.bin
python official_convert.py photo.jpg --mode none --output epd_official_none.bin
```
The utility saves a preview PNG and a 172800-byte packed BIN. Select the BIN directly on the same upload page (no re-quantization), or use `--upload` when connected to the frame AP.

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
