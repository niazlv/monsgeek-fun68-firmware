<div align="center">

# FUN68: open firmware

Open firmware for the **MonsGeek FUN68** magnetic keyboard, written from scratch.<br>
Per-key travel, gaming features, lighting, Bluetooth and 2.4 GHz, setup from the browser. Installs over USB, no need to open the case.

![Chip](https://img.shields.io/badge/chip-AT32F405%20·%20216%20MHz-4f8cff)
![USB](https://img.shields.io/badge/USB-8000%20reports%2Fs-4f8cff)
![Size](https://img.shields.io/badge/image-122%20KB-4f8cff)
[![License](https://img.shields.io/badge/license-MIT-ff7a3d)](LICENSE)

[**Download**](https://github.com/niazlv/monsgeek-fun68-firmware/releases/latest) · [**Open keytrace**](https://niazlv.github.io/monsgeek-fun68-firmware/) · [Install](#install) · [Features](#features) · [Fn keys](#fn-keys) · [**Русский**](README.md)

![Lighting effects: aurora, interference, fire, a wave from key presses, waves of two keys meeting, spiral](docs/img/effects.webp)

<sub>Not a camera recording. The picture is drawn by the same code that runs in the keyboard, built for the browser.</sub>

</div>

## What it is

It replaces the stock firmware completely. The keyboard still works as usual: over the cable, over Bluetooth with three devices, and through its own 2.4 GHz dongle. The computer needs no drivers or software, and all settings live in the keyboard.

The sensor under each key reports how deep the key is, not just whether it is pressed. Most features are built on that: an actuation point for each key, a gamepad made of keys, velocity-sensitive notes, statistics on how you type.

This is an unofficial project, not affiliated with MonsGeek or Akko. The web app and most of the documentation are in Russian.

## Will it fit my keyboard

Only the **MonsGeek FUN68**. Over USB it looks like this:

| What | VID:PID |
|---|---|
| keyboard on the cable | `3151:5030`, model number (`dev_id`) **2811** |
| bootloader | `3151:502A` |
| 2.4 GHz dongle | `3151:5038` |
| Bluetooth | `3151:5027` |

Other keyboards use `3151:5030` too, so check the `dev_id`. The flashing tool checks it as well and refuses any other model. One exception: if the keyboard is already in the bootloader, the model number cannot be read.

Tested on **one** keyboard, with an Apple Silicon Mac.

## The chip

| Part | What it is |
|---|---|
| MCU | marked `RY5088` (RongYuan), really an **Artery AT32F405**: Cortex-M4F, 216 MHz, High Speed USB |
| Radio | a separate **Panchip PAN1080** for Bluetooth and 2.4 GHz. It keeps its stock firmware |
| Keys | 68 Hall-effect sensors, depth measured in micrometres |
| Lighting | 68 WS2812 LEDs |

## Features

**Keys**
- An actuation point for each key, in 0.02 mm steps.
- Rapid trigger, normal and continuous.
- SOCD: last pressed, deepest or neutral.
- Mod-Tap, Toggle and DKS with up to four actions by depth.
- Every key and every Fn combination can be remapped, Fn itself included. 16 macros, which you can record on the keyboard.
- Four profiles.

![Key settings in keytrace](docs/img/app-settings.png)

**Lighting**
- 52 effects: 24 named after the MonsGeek ones and 28 new. You can build four more yourself.
- 16 reactions to key presses, which go on top of any effect.
- Waves from key presses add up as on water: two crests shine brighter, a crest and a trough cancel out.
- Next-letter hint, typing speed as colour, a red flash on a mistake.
- Everything can be set without a computer: Fn+Enter opens the light menu.

![The lighting tab](docs/img/app-light.png)

**Typing**
- Statistics on presses, speed, mistakes and the force spent after the key has already fired.
- A typing trainer and light-touch training.
- Five optional text modes, all off by default: automatic Russian/English, earlier actuation for likely keys, protection from brushed keys, typing ahead, and retyping lost text. The last one keeps recent text in the keyboard's RAM, passwords included.

![Typing statistics](docs/img/app-stats.png)

**Unusual things**
- Gamepad, mouse and velocity-sensitive MIDI over the cable.
- Scales, a magnetometer, a depth meter and a snake game on the LEDs.
- Your own names for the Bluetooth channels.

## Numbers

| What | Measured |
|---|---|
| Scan of all keys, on the cable | about 15,400 per second |
| USB reports | 8000 per second |
| Dongle reports | about 2000 per second |
| Bluetooth reports, Mac | up to 200 per second |
| Latency inside the keyboard, sensor to computer | 0.3 ms, median of 515 presses |
| Bluetooth use without lighting | about 86 hours |
| Sleep | about 15 days |

Battery figures are calculated from the measured current for a 3000 mAh battery. Nobody has run the keyboard down to empty.

## Fn keys

Hold Fn for half a second and the keys with functions light up.

| Fn and… | What it does |
|---|---|
| E, R, T | Bluetooth 1, 2, 3. Hold for 3 seconds to pair |
| Y | 2.4 GHz dongle. Hold for 3 seconds to pair again |
| U | cable |
| Z, X, C, V | profiles 1–4 |
| G | game mode: rapid trigger and SOCD on WASD, space and arrows |
| Tab | actuation point: press a key, then move it with the arrows |
| Q | record a macro |
| Enter | light menu |
| Del | next effect |
| ↑ ↓, `[` `]` | brightness, speed |
| `\`, `/` | colour, direction |
| ← → | reaction to key presses |
| L | lights off and on |
| B | battery level on the number row |
| O | Windows or Mac |
| 1 … = | F1–F12 |
| P, K, N | next-letter hint, heat map, light-touch training |
| D, M, W, S | depth meter, magnetometer, scales, snake |

If the settings get out of hand, hold Fn at power-up. The keyboard starts with the default layout, and nothing you saved is erased.

## Install

> [!WARNING]
> You do this at your own risk. The stock firmware and its settings will be erased: profiles, macros, lighting. The sensor calibration stays. You can go back to stock v506, and that path has been tested.

You need macOS, Python 3 and the cable. Keep a second keyboard at hand.

1. Get the project and the USB library.
   ```bash
   brew install hidapi
   ```
   ```bash
   git clone https://github.com/niazlv/monsgeek-fun68-firmware && cd monsgeek-fun68-firmware
   ```
2. Download the stock firmware in case you want to go back. The vendor's server keeps only the latest version, so do it now. The checksum is in [stock/README.md](stock/README.md).
   ```bash
   curl -o stock/2811_v506.download https://api2.rongyuan.tech:3816/download/fw_upgrade_file/2811_v506
   ```
3. Download the ready-made firmware.
   ```bash
   curl -LO https://github.com/niazlv/monsgeek-fun68-firmware/releases/latest/download/fun68-firmware.bin
   ```
4. Make sure it is the right keyboard. The answer should contain `8f fb 0a 00 00`, which is model 2811.
   ```bash
   python3 tools/fun68_read.py 143
   ```
5. Flash it. Without `--go` the command only shows what it would send. Do not unplug the cable until it finishes.
   ```bash
   python3 tools/fun68_flash.py flash fun68-firmware.bin --go
   ```

**Back to stock:**

```bash
python3 tools/fun68_flash.py flash stock/2811_v506.download --go
```

**If something goes wrong.** The vendor bootloader is never overwritten, and you can reach it without opening the case. The firmware goes there by itself after three failed starts in a row, and so does holding **Esc** while you plug in the cable. Then repeat step 5 or go back to stock.

## The keytrace app

A page for keys, lighting, macros, profiles, statistics and calibration. It runs in Chrome and Edge over the cable, the dongle or Bluetooth, and sends nothing anywhere. The interface is in Russian.

**[Open keytrace](https://niazlv.github.io/monsgeek-fun68-firmware/)** · [look around without a keyboard](https://niazlv.github.io/monsgeek-fun68-firmware/?demo)

After the first visit the page also works offline. You can run it yourself too:

```bash
python3 -m http.server 8068 --bind 127.0.0.1 --directory app
```

The address is then <http://127.0.0.1:8068>.

The official MonsGeek Driver also sees the keyboard as a FUN68. Press “read from device” there once, otherwise it shows the old settings.

## Build

You need `arm-none-eabi-gcc` (tested with 10.3-2021.10) and Python 3.

```bash
git submodule update --init
```
```bash
make -C firmware 08_wireless
```

The image is `firmware/build/08_wireless.bin`. The firmware itself is in [`firmware/src`](firmware/src), the eight examples lead up to it step by step, and [`docs`](docs) explains the sensors, radio, power, lighting and vendor protocol.

## Known gaps

- Nothing has been tested on Windows or Linux. Typing should work anywhere, but the scripts in `tools` are written for a Mac.
- Flashing from the browser has only been tested on a model of the keyboard. Use the command above.
- The stock Fn+Right Alt and the Fn+Backspace reset are missing.
- Snap Tap cannot be set from MonsGeek Driver. Use SOCD in keytrace instead.

## Thanks

- [TinyUSB](https://github.com/hathach/tinyusb): USB stack, MIT
- [echtzeit-solutions/monsgeek-akko-linux](https://github.com/echtzeit-solutions/monsgeek-akko-linux): protocol description
- [dot-agi/ry5088-flasher](https://github.com/dot-agi/ry5088-flasher): flashing RY5088 boards
- [peppapighs/libhmk](https://github.com/peppapighs/libhmk): another open firmware for magnetic keyboards
- [OPUS OpenSubtitles](https://opus.nlpl.eu) and WMT News Crawl: training text for the next-letter hint and language detection

Claude Code wrote the code, the analysis and the texts. [niazlv](https://github.com/niazlv) made the decisions and tested on the real keyboard.

## License

[MIT](LICENSE). The stock firmware is not included, because it is not ours. [stock/README.md](stock/README.md) says where to get it.
