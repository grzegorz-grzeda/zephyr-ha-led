# zephyr-ha-led

Minimal Zephyr RTOS showcase: an ESP32-C6 drives a WS2812 RGB LED (or strip) and four
relay outputs, and shows up in Home Assistant as an RGB light and four switches over MQTT. Mostly Zephyr defaults, little own code.

Tested on a **nanoESP32-C6 v1.0** (on-board WS2812 on GPIO8), built for the
`esp32c6_devkitc/esp32c6/hpcore` board, Zephyr `v4.5.0-1406-gdecee24b4fb`.

## Features

| Feature | How |
|---|---|
| Bootloader | MCUboot via sysbuild (swap using offset), **default development key** |
| Wi-Fi | Zephyr `wifi_credentials` in settings (NVS); auto-connect at boot and after disconnect; DHCPv4; power save off (mains powered) |
| Names | DNS from DHCP, `.local` via mDNS resolver; device answers as `zled-<mac>.local` |
| MQTT | Zephyr MQTT 3.1.1, broker host/port/user/password/topics in settings |
| Home Assistant | MQTT discovery, JSON-schema light, RGB + brightness, effects, transitions, availability (LWT), diagnostic sensors |
| State | Light and relay state survive reboots, power cuts and FOTA; boot policy off / on / last per output |
| LED | `led_strip` API, WS2812 over I2S, devicetree overlay |
| Relays | 4 GPIO outputs (`zephyr,user` `relay-gpios`), off at boot by default, HA switches |
| Shell | UART console: `wifi`, `net`, `kernel`, `settings`, `led`, `relay` |
| FOTA | MCUmgr SMP over UDP (port 1337): image + OS groups |

> **Not for production.** Images are signed with MCUboot's public development key, SMP
> is unauthenticated and MQTT is plain TCP. Anyone on your network can flash the device.

## Build and flash

From a Zephyr workspace (`west init` + `west update`, Zephyr SDK installed):

```sh
cd ~/zephyrproject
git clone https://github.com/grzegorz-grzeda/zephyr-ha-led apps/zephyr-ha-led
west build -p -b esp32c6_devkitc/esp32c6/hpcore --sysbuild apps/zephyr-ha-led -d apps/zephyr-ha-led/build
west flash -d apps/zephyr-ha-led/build --esp-device /dev/ttyACM0
```

The UART console is on the CH343 USB port, 115200 baud.

## Configure (shell)

Wi-Fi, stored in settings, the device connects at once and after every reboot:

```
wifi cred add -s <ssid> -k 1 -p <password>
wifi cred auto_connect
```

MQTT (strings; apply with a reboot):

```
settings write string app/host mybroker.local
settings write string app/port 1883
settings write string app/user <user>
settings write string app/pass <password>
settings write string app/prefix zled
settings write string app/discovery homeassistant
settings write string app/max_bri 100
settings write string app/fade_ms 500
kernel reboot cold
```

Defaults come from `Kconfig` (`APP_MQTT_HOST=homeassistant.local`, port 1883, prefix `zled`,
discovery prefix `homeassistant`, max brightness 100 %, default fade 500 ms).

LED test: `led rgb 255 0 0`, `led rgb 0 0 255 2000` (2 s fade), `led bri 64`, `led fx rainbow`,
`led fx none`, `led off`.

Relay test: `relay` lists them, `relay 2 on`, `relay 2 off`, `relay 2 toggle`.

### State after a reboot

The light and the relays are saved a few seconds after each change (`state/light`,
`state/relays`) and come back after a reboot, a power cut or a FOTA update, per boot policy:

| Policy | At power-on |
|---|---|
| `off` | off (color, brightness and effect still restored for the next on) |
| `on` | on |
| `last` | as before the reboot |

Defaults: light `last`, relays `off` (never switch a mains load on by surprise).
`led boot` shows it, `led boot off` sets and stores it; `relay boot` lists all,
`relay boot 2 last` sets relay 2. The light fades in at boot with the default fade.

### Diagnostics

The device publishes `zled/<id>/diag` on connect and every minute; HA shows it as diagnostic
sensors on the device page: Wi-Fi signal (dBm), Wi-Fi network, IP address, Uptime and Last reset
(`power-on`, `software`, `watchdog`, `brownout`, ...). Uptimes that keep starting over, or a reset
reason other than `software` / `power-on`, point at crashes or power trouble; a signal below
about -75 dBm explains flaky FOTA.

### Effects and transitions

HA shows an Effect list on the light: None, Rainbow, Breathe, Chase, Fire, Candle, Strobe,
Twinkle. The device renders them itself (about 33 frames/s), so they stay smooth without
MQTT traffic. Fire and Candle use their own colors; the others use the light's color.
Chase runs along a strip; on a single LED it blinks. Pick None to stop an effect.

`transition` (seconds, fractions allowed) fades color and brightness, also on/off. Without
it (UI clicks, shell commands without `[ms]`) the default fade applies: `app/fade_ms`,
`led fade` shows it, `led fade 1000` sets and stores it, `led fade 0` turns it off.
An explicit `transition: 0` is always instant.

Colors fade through HSV, the short way round the hue wheel: red → blue passes magenta,
red → green passes yellow, no dark or muddy middle. Brightness fades linearly in perceived
level; gamma correction (2.2) turns it into LED duty, so dimming looks even.

```yaml
action: light.turn_on
target: {entity_id: light.zled_404cca57c89c}
data: {rgb_color: [255, 80, 0], transition: 3}
```

### Maximum brightness

`app/max_bri` (1-100 %) caps the physical LED output, e.g. to limit a strip's current. It
applies after gamma correction, so 40 % means 40 % of the full-white current.
Home Assistant still sees and sends the full 0-255 brightness; the cap is applied on top.
`led max` shows it, `led max 40` sets and stores it and applies it at once.

## MQTT topics

`<id>` is the chip's hardware ID (Wi-Fi MAC, lowercase hex).

| Topic | Direction | Payload |
|---|---|---|
| `homeassistant/light/zled_<id>/config` | out, retained | HA discovery |
| `zled/<id>/status` | out, retained, LWT | `online` / `offline` |
| `zled/<id>/state` | out, retained | `{"state":"ON","color_mode":"rgb","brightness":255,"color":{"r":255,"g":0,"b":0},"effect":"None"}` |
| `zled/<id>/set` | in | same JSON, any subset of fields, plus `"transition":1.5` |
| `homeassistant/switch/zled_<id>_relay<n>/config` | out, retained | HA discovery, n = 1..4 |
| `zled/<id>/relay/<n>/state` | out, retained | `ON` / `OFF` |
| `zled/<id>/relay/<n>/set` | in | `ON` / `OFF` |
| `homeassistant/sensor/zled_<id>_<key>/config` | out, retained | HA discovery, key = `rssi`, `ssid`, `ip`, `uptime`, `reset` |
| `zled/<id>/diag` | out, every minute | `{"rssi":-77,"ssid":"...","channel":10,"ip":"10.0.20.45","uptime":3600,"reset":"power-on"}` |

The device appears in HA automatically (MQTT integration, discovery on).

## FOTA over the network (SMP/UDP)

With [smpmgr](https://github.com/intercreate/smpmgr) (`pip install smpmgr`):

```sh
IMG=apps/zephyr-ha-led/build/zephyr-ha-led/zephyr/zephyr.signed.bin
smpmgr --ip zled-<id>.local --mtu 1024 image upload $IMG
smpmgr --ip zled-<id>.local image state-read          # note slot 1 hash
smpmgr --ip zled-<id>.local image state-write <hash>  # mark for test
smpmgr --ip zled-<id>.local os reset
```

A full upload takes 15–30 s. If it stops part-way, run `image upload` again; `--mtu 512`
sends smaller chunks and is a good fallback.

Failed uploads come from the Wi-Fi link, not from the device's buffers. At -77 dBm the AP
occasionally dropped the device mid-upload, and at -88 dBm it happened every time.
`wifi status` shows the RSSI. While the link is down, MQTT logs `ENOBUFS` (-105) and SMP goes
quiet for up to a minute until Wi-Fi reconnects. Aim for -70 dBm or better, or flash over USB.

MCUboot swaps to the new image; the app confirms itself on boot. If it never boots far
enough to confirm, the next reset reverts to the old one.

## Pins (nanoESP32-C6)

| GPIO | Use |
|---|---|
| 8 | on-board WS2812 (I2S data) |
| 18, 19, 20, 21 | Relay 1-4 (SSR inputs, active high, 3.3 V) |
| 22 | free, kept for an external LED strip |
| 16, 17 | UART0 console (CH343) |

Relays avoid strapping (4, 5, 8, 9, 15), JTAG (4-7), USB (12, 13), UART0 (16, 17),
flash (24-30) pins, and the board DTS's SPI2/I2C0 pins (2, 6, 7, 10).

Relays are off at boot and after every reset. Between reset and `relay_init` the pins are
inputs: add a 10 kΩ pull-down per SSR input so a floating pin never switches a load.
An SSR's input LED needs a few mA; check that the GPIO (about 20 mA max) can drive it,
or use a transistor. Mains wiring is at your own risk.

## Another LED strip

Edit `boards/esp32c6_devkitc_esp32c6_hpcore.overlay`: change `I2S_O_SD_GPIO8` to the
strip's data pin (GPIO22 is kept free for it) and `chain-length` to its LED count. Color order is in `color-mapping`.

## License

Apache-2.0
