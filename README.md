# HV-Can-ESP-Lab

Firmware for a CAN lab on the [Waveshare ESP32-C6-Touch-LCD-1.47](https://www.waveshare.com/wiki/ESP32-C6-Touch-LCD-1.47).
The board is an ESP32-C6 with a 172×320 JD9853 display and an AXS5106L touch controller.

Two ESP-IDF projects:

| Project | What it does |
| --- | --- |
| [`hv_can_logger`](hv_can_logger) | Touch UI that logs, sends and filters CAN frames, and prints the same frames on USB serial. |
| [`simple_example`](simple_example) | Headless sender. Transmits a rising counter on ID 1337 once a second and prints every TX and RX frame. |

Both projects talk classic CAN 2.0 at **500 kbit/s** through an external transceiver.

## Hardware

The ESP32-C6 has no CAN transceiver. GPIO6 and GPIO5 are logic-level signals and need a 3.3 V transceiver (for example SN65HVD230) between the board and the bus.

| Signal | GPIO | Notes |
| --- | --- | --- |
| CAN TX | 6 | To the transceiver TXD |
| CAN RX | 5 | From the transceiver RXD |
| LCD SCLK / MOSI / CS / DC / RST / BL | 1 / 2 / 14 / 15 / 22 / 23 | On-board display |
| Touch SDA / SCL / RST | 18 / 19 / 20 | AXS5106L at I2C address 0x63 |
| SD card CS | 4 | Held high so the SD slot stays off the shared SPI bus |

CANH goes to CANH and CANL to CANL. The board and the other node need a common ground, and the bus needs 120 Ω at each end. A frame is only sent successfully when another node acknowledges it. With the board alone, transmits fail and the controller goes bus-off, then recovers.

USB-C is power, flashing and the serial console (USB Serial/JTAG).

## Build and flash

[ESP-IDF 6.0](https://docs.espressif.com/projects/esp-idf/en/v6.0/esp32c6/) or newer. Export the environment once per shell, then build from the project directory.

```bash
. $HOME/esp/v6.0/esp-idf/export.sh

cd hv_can_logger          # or simple_example
idf.py set-target esp32c6
idf.py -p /dev/ttyACM0 flash monitor
```

`hv_can_logger` downloads LVGL 9 and `esp_lvgl_port` on the first build. The resolved versions are pinned in `hv_can_logger/dependencies.lock`.

The chip reports 8 MB of flash while the image header says 2 MB. That warning is expected: the default partition table uses the first 2 MB.

## hv_can_logger

Four pages, selected from the tab bar:

- **Log.** Newest frames first, up to 24. Each row is direction, time and ID, then the data bytes. The header shows the bitrate (tap to cycle 125k, 250k, 500k, 1M) and the bus health (OK, WARN, OFF).
- **Send.** Build a frame: ID, EXT, eight data bytes, DLC, RTR. The hex keypad edits the highlighted field. Send queues the frame and returns to the log.
- **Filter.** All shows every ID. List shows frames matching an enabled rule. A rule is an ID, a mask (a 1 bit must match) and STD or EXT. Up to eight rules. The hardware filter is used when exactly one rule is enabled; otherwise every frame is accepted in hardware and filtered in software.
- **Time.** Set the clock. Until it is set, the log shows time since boot. Afterwards each row shows `HH:MM:SS`. The clock is the time you enter, with no timezone, and it clears when power is removed.

The same frames are printed on the USB serial port. Before the clock is set:

```text
(12.345678) RX 123 [4] DE AD BE EF
```

After the clock is set:

```text
(2026-12-02 08:18:01.345678) RX 123 [4] DE AD BE EF
```

Bitrate and filter settings are stored in NVS and restored on boot.

If red and blue are swapped, set `LCD_BGR` to 1 in [`hv_can_logger/main/app_config.h`](hv_can_logger/main/app_config.h). Touch orientation is `TOUCH_MIRROR_X` / `TOUCH_MIRROR_Y` in the same file. The current mapping mirrors Y only.

## simple_example

No display and no extra tasks. `app_main` starts CAN, then once a second sends standard ID 1337 with a little-endian `uint32` counter in the first four data bytes. Incoming frames and finished transmissions are printed on the USB serial port:

```text
CAN up, 500 kbit/s, sending id 1337
TX 1337 [4] 00 00 00 00
TX 1337 [4] 01 00 00 00
RX 123 [4] DE AD BE EF
```

A transmission that is not acknowledged is printed with `failed` on the end. Pins, bitrate and the sample point (87.5%, matching a typical USB-CAN adapter) are the `#define`s at the top of [`simple_example/main/main.c`](simple_example/main/main.c).

## Host side

With a SocketCAN adapter such as a PCAN-USB:

```bash
sudo ip link set can0 up type can bitrate 500000
candump -td can0
cansend can0 123#DEADBEEF
```

ID 1337 is `539` in hex, so the counter frames show up as `539 [4]`. If the adapter drops to bus-off, restart it before the next test:

```bash
sudo ip link set can0 type can restart
```
