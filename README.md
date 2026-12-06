# ESP32-C3 + SN65HVD230 CAN test

> **Full write-up:** [ESP32-C3 and SN65HVD230 CAN module: why the Huawei R4850G2 did not answer, and how to test your module](https://esp32-lab.techmediaconsulting.com/projects/esp32-c3-sn65hvd230-can-test/) on ESP32 Lab: what to check, and why a defective module is easy to miss.

First attempt at a Huawei R4850G2 controller: the ESP32-C3's built-in CAN controller (TWAI) with an SN65HVD230 transceiver module. The PSU did not react in my setup and the modules turned out to be defective; the working version uses an MCP2515 module instead.

The sketch is kept as a test and a starting point. It starts the driver in `TWAI_MODE_NO_ACK`, so the ESP32 can transmit without any other node on the bus. With a real PSU, switch to `TWAI_MODE_NORMAL`.

## What it does

- Rotary encoder sets voltage (42 to 58.5 V) and current limit (0 to 50 A)
- Short click: switch between voltage and current; long press: save to flash and to the PSU (offline values)
- Resends the online values every second (the PSU falls back to its offline values if commands stop)
- Bus-off recovery in the main loop
- Blinking `NC` when no CAN frame has been received for 3 seconds

## Pins

| Function | GPIO |
|---|---|
| CAN TX / RX | 3 / 4 |
| OLED SDA / SCL | 5 / 6 |
| Encoder A / B / SW | 7 / 10 / 1 |

## CAN frame

Extended ID `0x108180FE`, 125 kbit/s, 8 data bytes: `01 CMD 00 00 V3 V2 V1 V0`. Voltage = volts x 1024, current = amps x 20. CMD `0x00` / `0x03` are online voltage / current, `0x01` / `0x04` are offline (stored in the PSU).

## Build

Arduino IDE with the ESP32 board package (`ESP32C3 Dev Module`) and the `U8g2` library. `driver/twai.h` and `Preferences` are part of the ESP32 core.

## License

MIT, see the LICENSE file.

## More from ESP32 Lab

- [Testing an MCP2515 CAN module with an ESP32-C3: SPI check, loopback and listen-only](https://esp32-lab.techmediaconsulting.com/projects/mcp2515-esp32-c3-test/)
- [Control a Huawei R4850G2 power supply over CAN with an ESP32-C3 and MCP2515](https://esp32-lab.techmediaconsulting.com/projects/r4850g2-can-controller/)

All projects: <https://esp32-lab.techmediaconsulting.com/>