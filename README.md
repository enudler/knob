# Knob

A touchscreen remote with a real knob for Sonos speakers. It runs on a Waveshare ESP32-S3 3.5" board, talks to the speakers directly over your Wi-Fi, and needs no hub, app or cloud account.

![Knob on a table, showing the song that is playing](docs/front.jpg)

| ![Side view with the knob](docs/side.jpg) | ![Back corner with the USB-C port](docs/usb.jpg) |
|---|---|

**[3D print files on MakerWorld](https://makerworld.com/en/models/3984081-knob-touchscreen-remote-for-sonos-esp32-s3)** · [Parts](#parts) · [Wiring](#wiring-the-knob) · [Install](#install)

A personal project, not affiliated with Sonos, Waveshare or any other company named here.

## What it does

- Shows what is playing, with album art, and opens on the room that is playing.
- Volume, mute, play/pause and skip, by knob or touch.
- **Audio format badge**: Dolby Atmos, Dolby 5.1, Lossless 24/44.1 and so on, when the speaker reports it.
- Room switching and grouping, Sonos favorites, Sub and Surround levels.
- **TV mode** when a Sonos soundbar plays the TV: Night Sound, Speech Enhancement, Sub and Surround switches.
- **Optional TV box** through Home Assistant: title, poster, timeline, play/pause and arrow keys. See [TV box](#tv-box-optional).
- Runs on a battery: dims after 30 s (15, 30 or 60, set on the screen), screen off 15 s later, deep sleep after 3 min (1 to 15). Wakes straight to the last screen.
- Charges at 600 mA by default (300, 600 or 1000, set on the screen). While it charges, the screen shows about how long until full.
- Settings on the touchscreen (tap the battery): Fast connect, sleep time, dim time, brightness, charge speed and sounds. With Fast connect on, reserve the knob's address in your router.

| Knob | Action |
|---|---|
| Turn | Volume, or the selected level |
| Click | Unmute if muted, otherwise play/pause; mute in the volume dial and on TV sound |
| Double-click | Sub and Surround levels |
| Hold ~1 s | Choose a room |
| Hold 5 s | Sleep; click to wake |

## Parts

No soldering. Prices are from AliExpress in December 2026, before VAT.

| Part | Notes | Price | Link |
|---|---|---|---|
| Waveshare **ESP32-S3-Touch-LCD-3.5** | Not the `3.5B`: it has a different display chip and will not work | ₪104 | [Product](https://www.waveshare.com/esp32-s3-touch-lcd-3.5.htm) · [Docs](https://docs.waveshare.com/ESP32-S3-Touch-LCD-3.5) |
| 3.7 V LiPo battery, 3000 mAh, MX1.25 2-pin plug | Optional; the board also runs from USB-C | ₪48 | [Search](https://www.aliexpress.com/w/wholesale-3.7v-3000mah-lipo-mx1.25.html) |
| EC11 rotary encoder module, 5 pins | | ₪6 | [Search](https://www.aliexpress.com/w/wholesale-ec11-rotary-encoder-module.html) |
| 5 Dupont wires, **male to female** | | ₪4 | [Search](https://www.aliexpress.com/w/wholesale-dupont-male-to-female-10cm.html) |
| Mini speaker, 8 Ω, MX1.25 | Clicks and chimes; ours came with the board | | |

![The parts laid out: board, battery, speaker and knob encoder with its wires](docs/parts.jpg)

### 3D printed case

Print files and an assembly guide are on [MakerWorld](https://makerworld.com/en/models/3984081-knob-touchscreen-remote-for-sonos-esp32-s3). It takes about 94 g of PETG and 4 hours, with no supports and no screws. Print the back cover in PETG: its clips have to bend, and PLA can snap.

The case fits these exact parts:

- **Battery:** size 103665 (65 × 36.4 × 10 mm)
- **Encoder:** EC11 on a small round board, with a 20 mm splined shaft (6 mm), pins straight back, nut and washer
- **Speaker:** 15 × 11 mm

> **Battery warning:** check polarity against the `+` and `-` printed next to the `BAT` socket before plugging in. Many packs are wired the other way round, and a reversed LiPo can destroy the board or catch fire.

### Wiring the knob

![Where the five wires go](docs/wiring.png)

Rows are counted from the `BAT` socket. All pin names are in [Waveshare's pinout](https://docs.waveshare.com/ESP32-S3-Touch-LCD-3.5).

| Knob module | Header hole | Signal |
|---|---|---|
| `KEY` or `SW` | Row 3, board edge side | GPIO21 |
| `S1` or `CLK` | Row 8, inner side | GPIO17 |
| `S2` or `DT` | Row 9, inner side | GPIO18 |
| `GND` | Row 15, inner side | GND |
| `5V`, `+` or `VCC` | Row 16, inner side | 3V3 |

> Power the module from **3V3 only**, even if its pin says 5V. Row 1 carries 5 V and battery voltage: never put a knob wire there.

If it turns the wrong way, swap the `S1` and `S2` wires.

## Install

You need [PlatformIO](https://platformio.org/) and a USB-C data cable.

```bash
pio run -e esp32s3 -t upload
```

The screen then shows a Wi-Fi name and password. Join it, open `http://192.168.4.1` and enter your home Wi-Fi. To change settings later, hold the board's `BOOT` button for 3 seconds.

## TV box (optional)

If your TV box is already in [Home Assistant](https://www.home-assistant.io/), Knob can show and control it while the soundbar plays the TV.

| Box | Status |
|---|---|
| Apple TV | Developed on this one |
| Android TV / Google TV, Roku | Commands taken from the Home Assistant docs, **not tested**. Reports welcome |
| Any other media player | Title, timeline and play/pause only |

What you see depends on the app: Plex reports everything, Netflix only its name.

1. In Home Assistant, create a separate user **without** administrator rights, sign in as that user and create a long-lived access token.
2. Hold `BOOT` for 3 seconds and fill in the TV box section of the setup page.

## Security

- Knob has no cloud connection and opens no ports in normal use.
- Wi-Fi password and Home Assistant token are stored unencrypted on the board, and the token travels over plain HTTP on your network. Use a limited user, and revoke the token if you lose the board.
- Knob sends that token only to a home address: a private IP, or a `.local` name. Changing the address asks for the token again.
- Sonos speakers accept commands from any device on your network. Knob does not change that.
- Album art is loaded from the address the speaker or player gives, without checking HTTPS certificates.
- The music format badge uses the speakers' undocumented local interface, so a Sonos update may break it. Only the badge would disappear.

## Development

```bash
pio test -e native                 # unit tests, no board needed
```

`lib/knob_core` holds the state machine and parsers and has no Arduino code. `src` holds the screen, networking and board support. All network traffic runs on a background task (`src/net_worker.cpp`), so the screen never waits for it.

For updates over Wi-Fi, copy `src/secrets.example.h` to `src/secrets.h`, set `KNOB_OTA_PASSWORD`, flash once over USB, then:

```bash
pio run -e esp32s3_ota -t upload
```

The same password opens `http://knob.local/status` (user `knob`), which shows signal strength, memory and the last album art download.

Never publish a binary built with a `src/secrets.h` present: its values are inside.

## License

Code: [MIT](LICENSE). The case and the product photos: [CC BY 4.0](https://creativecommons.org/licenses/by/4.0/), from the MakerWorld page.
