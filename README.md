# tele-sketch: Real-time Wireless Sketching with ESP-IDF

**`tele-sketch`** is an ESP-IDF project for sketching together over a long distance. Two
boards share one canvas, each with a joystick and a 4" TFT. Stroke events travel between
them over MQTT, so the two ends do not have to be on the same network or even in the same
country.

---

## Features

* **Long Distance:** Both boards dial out to a broker, so neither needs a public address
  and neither cares what router it sits behind.
* **Shared Canvas:** Strokes, undo, clear and palette changes all travel both ways.
* **Works Offline:** The sketchpad is fully usable with no network at all. Strokes drawn
  while a board is off are queued by the broker and arrive when it comes back.
* **Undo by Replay:** Undo rebuilds the affected patch from a stroke log, so taking back
  your own stroke never rubs out part of your peer's.
* **Joystick Controls:** Analog cursor, calibrated at boot, speed scaled to deflection.
* **Colour Wheel:** Hold the colour button and aim the stick. Angle picks hue, distance
  picks intensity.
* **Persistence:** The canvas survives a reset.
* **Browser Viewer:** A static page watches the same room from anywhere.

---

## Hardware

* **Microcontroller:** ESP32-S3-WROOM-1-N8R2, 8MB flash and 2MB quad PSRAM
* **Screen:** ILI9486 4" TFT over 4 wire SPI, 480x320 landscape
* **Input:** two axis analog joystick with click, plus 7 momentary buttons

### Pin map

| Net | GPIO | | Net | GPIO |
|-----|------|-|-----|------|
| `JS_X` | IO4 | | `LCD_SCK` | IO12 |
| `JS_Y` | IO5 | | `LCD_SDI` | IO11 |
| `B5` joystick click | IO6 | | `LCD_DC/RS` | IO9 |
| `B1` | IO7 | | `LCD_CS` | IO10 |
| `B2` | IO1 | | `LCD_RESET` | IO14 |
| `B3` | IO2 | | `BOOT` | IO0 |
| `B4` | IO8 | | `RESET` | EN |
| `MENU` SW6 | IO36 | | `USB_DM` / `USB_DP` | IO19 / IO20 |
| `SPARE` SW7 | IO35 | | | |

`MENU` and `SPARE` are only free because the module is N8R2 with quad PSRAM. An N16R8
would be using IO35 to IO37 for octal PSRAM.

### Controls

| Button | Press | Hold |
|--------|-------|------|
| `B4` draw | | draw or erase |
| `B1` colour | swap palette | colour wheel |
| `B2` tool | cycle brush size | swap brush and eraser |
| `B3` undo | undo | clear |
| `B5` joystick click | swap brush and eraser | |
| `MENU` SW6 | save the canvas now | |
| `SPARE` SW7 | nothing yet | |

---

## Building

Needs **ESP-IDF v5.5.1**, CMake and Python. Everything the project cannot run without is
in `sdkconfig.defaults`, so a fresh clone configures itself.

```
idf.py build
idf.py erase-flash      # only needed the first time, the partition table is custom
idf.py flash monitor
```

`erase-flash` matters because `partitions.csv` uses a 2MB app slot and adds a 512K
`canvas` slot. Flashing over an older single app layout will not work.

## Configuring

```
idf.py menuconfig
```

Under **tele-sketch**: WiFi SSID and password, broker URI, broker username and password,
room, and device id. The room has to match on both boards and the device id has to differ.

These seed NVS the first time the board boots. After that NVS wins, so changing network or
broker does not need a rebuild.

## Broker

See [deploy/](deploy/). Mosquitto on a home server, published by a Cloudflare tunnel as
`wss://mqtt.<your domain>/mqtt`. Websockets on 443 rather than native MQTT on 8883,
because Cloudflare's free plan proxies HTTP and HTTPS only.

## Viewer

[viewer/](viewer/) is a static page. Serve it from anywhere, fill in the broker URL and
room, and it draws along live. No build step and no libraries.

## Tests

The canvas, undo and packing code builds and runs on a PC with no board attached:

```
./test/host/build.sh
```

---

## Layout

| | |
|-|-|
| `main/main.cpp` | display setup, inputs, draw loop |
| `main/canvas.cpp` | canvas, stroke log, replay undo, colour |
| `main/storage.cpp` | saving the canvas to flash |
| `main/net.cpp` | settings, WiFi, MQTT link |
| `main/strokes.hpp` | the stroke event, same shape in the log and on the wire |
