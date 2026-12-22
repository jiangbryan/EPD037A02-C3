# ESP32-C3 isolated Wi-Fi diagnosis (v0.4-wifi-test)

**Never connect the panel during this test.** This is an independent diagnostic branch; it does not build any panel-driver code, does not change panel GPIOs, and does not serve an image upload page. The original v0.3 and v0.4 photo firmware remain unchanged.

1. Disconnect all 8 panel wires with USB off. Check the new board's solder joints and power rails for shorts. Connect the bare board using its USB data port and confirm there is no abnormal heat.
2. Flash the merged `EPD037A02_C3_v0.4-wifi-test.factory.bin` at 0x0, open USB serial at 115200 and observe WAIT_W and die temperature. The radio is OFF after any reboot.
3. If the board is stable and not unusually hot, type lowercase **w** in miniterm. Only one Wi-Fi activation per reset. Each initialization stage is printed; connect a nearby phone to **EPD-WiFi-Test**, password **EPDphoto2026**. No internet or webpage is provided.
4. Observe AP_ON, CLIENT_CONNECTED, CLIENT_IP_ASSIGNED, temperature and uptime. Type **q** to stop Wi-Fi at any time. Automatic stop after 300 seconds or on the die temperature guard. If USB disconnects unexpectedly, any external component becomes abnormally hot, or the board smells/behaves unusually, physically disconnect USB power immediately; do not rely on the software guard.
5. The PHY TX power is capped at 10 dBm at build time, then 5 dBm after Wi-Fi start (API mapping). A die-temperature reading does NOT measure the regulator, switch, solder joints, or guarantee hardware safety. This test does not establish the cause of the prior board damage.

The diagnosis logs reset reasons, startup steps, free heap and internal chip temperature. It does not automatically retry Wi-Fi after failures or resets. No wired panel, no HTTP server, no auto refresh.
