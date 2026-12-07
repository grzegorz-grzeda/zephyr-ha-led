# zephyr-ha-led

Minimal Zephyr RTOS showcase: an ESP32-C6 drives a WS2812 RGB LED (or strip) and shows up
in Home Assistant as an RGB light over MQTT. Mostly Zephyr defaults, little own code.

Tested on a **nanoESP32-C6 v1.0** (on-board WS2812 on GPIO8), built for the
`esp32c6_devkitc/esp32c6/hpcore` board, Zephyr `v4.5.0-1406-gdecee24b4fb`.

## Features

| Feature | How |
|---|---|
| Bootloader | MCUboot via sysbuild (swap using offset), **default development key** |
| Wi-Fi | Zephyr `wifi_credentials` in settings (NVS); auto-connect at boot and after disconnect; DHCPv4; power save off (mains powered) |
| Names | DNS from DHCP, `.local` via mDNS resolver; device answers as `zled-<mac>.local` |
| MQTT | Zephyr MQTT 3.1.1, broker host/port/user/password/topics in settings |
| Home Assistant | MQTT discovery, JSON-schema light, RGB + brightness, availability (LWT) |
| LED | `led_strip` API, WS2812 over I2S, devicetree overlay |
| Shell | UART console: `wifi`, `net`, `kernel`, `settings`, `led` |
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
kernel reboot cold
```

Defaults come from `Kconfig` (`APP_MQTT_HOST=homeassistant.local`, port 1883, prefix `zled`,
discovery prefix `homeassistant`, max brightness 100 %).

LED test: `led rgb 255 0 0`, `led bri 64`, `led off`.

### Maximum brightness

`app/max_bri` (1-100 %) caps the physical LED output, e.g. to limit a strip's current.
Home Assistant still sees and sends the full 0-255 brightness; the cap is applied on top.
`led max` shows it, `led max 40` sets and stores it and applies it at once.

## MQTT topics

`<id>` is the chip's hardware ID (Wi-Fi MAC, lowercase hex).

| Topic | Direction | Payload |
|---|---|---|
| `homeassistant/light/zled_<id>/config` | out, retained | HA discovery |
| `zled/<id>/status` | out, retained, LWT | `online` / `offline` |
| `zled/<id>/state` | out, retained | `{"state":"ON","color_mode":"rgb","brightness":255,"color":{"r":255,"g":0,"b":0}}` |
| `zled/<id>/set` | in | same JSON, any subset of fields |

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

A full upload takes about 15 s. If a chunk times out, run `image upload` again.

MCUboot swaps to the new image; the app confirms itself on boot. If it never boots far
enough to confirm, the next reset reverts to the old one.

## Another LED strip

Edit `boards/esp32c6_devkitc_esp32c6_hpcore.overlay`: change `I2S_O_SD_GPIO8` to the
strip's data pin and `chain-length` to its LED count. Color order is in `color-mapping`.

## License

Apache-2.0
