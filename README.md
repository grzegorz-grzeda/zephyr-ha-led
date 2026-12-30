# zephyr-ha-led

Minimal Zephyr RTOS showcase: an ESP32-C6 drives a WS2812 RGB LED (or strip) and four
relay outputs, and shows up in Home Assistant as an RGB light and four switches over MQTT. Mostly Zephyr defaults, little own code.

Tested on a **nanoESP32-C6 v1.0** (on-board WS2812 on GPIO8), built for the
`esp32c6_devkitc/esp32c6/hpcore` board, Zephyr `v4.5.0-1406-gdecee24b4fb`.

## Features

| Feature | How |
|---|---|
| Bootloader | MCUboot via sysbuild (swap using offset), downgrade prevention, ECDSA P-256: boots only images signed with the production key `home-fw-signing-a` |
| Setup | No Wi-Fi stored (first boot, factory reset): open AP `zled-<id>` with a captive portal; the configuration page sets Wi-Fi, MQTT and the rest |
| Web page | All settings on `http://zled-<mac>.local/`, admin password (HTTP Basic), passwords write-only |
| Wi-Fi | Zephyr `wifi_credentials` in settings (NVS); auto-connect at boot and after disconnect; DHCPv4; power save off (mains powered) |
| Names | DNS from DHCP, `.local` via mDNS resolver; device answers as `zled-<mac>.local` |
| MQTT | Zephyr MQTT 3.1.1, broker host/port/user/password/topics in settings |
| Home Assistant | MQTT discovery, JSON-schema light, RGB + brightness, effects, transitions, flash, Progress slider, power-on behavior, maximum output, Identify, availability (LWT), diagnostic sensors |
| HTTP API | `GET`/`POST /api/light` with a bearer token made on the page: the light from scripts (progress bars, pass/fail colors), mirrored to HA |
| State | Light and relay state survive reboots, power cuts and FOTA; boot policy off / on / last per output |
| Button | BOOT (GPIO9): short press toggles the light, 10 s hold = factory reset |
| Timers | Auto-off per relay (stored, HA number), one-shot `relay <n> on <s>` in the shell |
| Health | Task watchdog (system work queue, MQTT thread) on the hardware one; a new image is confirmed only after it reaches the broker |
| Updates | HA update entity: installed version vs. the latest GitHub release, **Install** downloads it over HTTP from HA; HA Restart button |
| LED | `led_strip` API, WS2812 over I2S; one build for the board's LED (GPIO8) or a strip on GPIO22 or another free pin (up to 300 LEDs), pin and length set at runtime |
| Clock | SNTP (router's server from DHCP, else `pool.ntp.org`), POSIX time zone with daylight saving, real-time log timestamps |
| Climate | Optional sensors on I2C (GPIO6/7): SHT3x or AHT20 (temperature, humidity), BMP280 (pressure) in HA, offsets, read interval |
| Relays | 4 GPIO outputs (`zephyr,user` `relay-gpios`), off at boot by default, HA switches; the Relays tab names each output pin |
| CI/CD | GitHub Actions: build and unit tests (`native_sim`) on every push and PR; tag `v*` → draft release (unsigned app and its imgtool arguments, dev-signed app, production and dev MCUboot, SPDX SBOM); the owner signs the app locally and publishes |
| Shell | UART console: `wifi`, `net`, `kernel`, `settings`, `led`, `relay`, `climate`, `node` (`node config`, `node clock`, `node diag`, `node fota`, `node web`) |
| FOTA | MCUmgr SMP over UDP (port 1337): image + OS groups |

> **Not hardened.** SMP is unauthenticated, MQTT and the configuration page are plain
> TCP/HTTP: anyone on your network can upload an image or change settings. MCUboot boots only
> images signed with the production key `home-fw-signing-a`, whose private half never leaves
> the owner's password manager. No secure boot or flash encryption yet.

## Build and flash

The Node core (Wi-Fi and setup mode, configuration page, FOTA over HTTP and SMP, settings over
SMP, clock, watchdog, diagnostics, MQTT and the Home Assistant base entities) comes from the
Zephyr module [g2labs-zephyr-node-core](https://github.com/grzegorz-grzeda/g2labs-zephyr-node-core).
This repo holds the light, the effects, the relays, the climate sensor and their settings,
entities and API (`src/fields.c`, `src/ha.c`, `src/web_app.c`).

The repo is a west manifest (`west.yml`) pinning the Zephyr commit it's tested against and
the Node core.
Fresh workspace (Zephyr SDK with the `riscv64-zephyr-elf` toolchain installed):

```sh
mkdir zled-ws && cd zled-ws
git clone https://github.com/grzegorz-grzeda/zephyr-ha-led
west init -l zephyr-ha-led && west update && west blobs fetch hal_espressif
west build -p -b esp32c6_devkitc/esp32c6/hpcore --sysbuild zephyr-ha-led -d build \
  -- -DSB_EXTRA_CONF_FILE=sysbuild-dev.conf
west flash -d build --esp-device /dev/ttyACM0
```

`sysbuild-dev.conf` makes the **dev/bench** variant: MCUboot trusts only MCUboot's public ECDSA
development key and the app is signed with it. Anyone can sign images for that key: flash it
on a bench board, never on a production Node. Without it you get the **production** build
(`sysbuild.conf`): MCUboot trusts only the production key `home-fw-signing-a`
(`keys/home-fw-signing-a.pub.pem`) and the app stays unsigned (`zephyr.signed.bin` carries a
hash, no signature), with the imgtool arguments of its build in `zephyr/zephyr.imgtool-args`.
It boots only once the owner has signed it (see Releases).

Unit tests of the pure logic (progress bar, number parsing, boot policies, effects) and of
zled's settings, Home Assistant Discovery and page tabs on the Node core run on the host, no
board needed:

```sh
west twister -T zephyr-ha-led/tests -p native_sim/native/64
```

It also builds inside an existing Zephyr workspace (e.g. as `apps/zephyr-ha-led`) at a
close enough Zephyr revision; if that workspace's manifest does not list the Node core, add
`-- -DZEPHYR_EXTRA_MODULES=<path to g2labs-zephyr-node-core>` to `west build` and
`-x ZEPHYR_EXTRA_MODULES=<path>` to `west twister`.

Or take a release: `zephyr-ha-led-v*.signed.bin` for FOTA and `mcuboot-v*.bin` for USB at 0x0
(production Nodes); `zephyr-ha-led-v*.dev-signed.bin` with `mcuboot-dev-v*.bin` for a bench board.

### Releases (CI/CD)

`.github/workflows/build.yml` builds on every push and pull request: the production and the dev
variant, the unit tests and the tests of `scripts/sign_release.py`. CI never holds the
production key. A `vX.Y.Z` tag must match `VERSION`; CI then makes an SPDX SBOM
(`west spdx`) and a **draft** GitHub release with the tag's CHANGELOG section as notes and:

| Asset | What |
|---|---|
| `zephyr-ha-led-vX.Y.Z.bin` | the production build's app, unsigned: the payload the owner signs |
| `zephyr-ha-led-vX.Y.Z.imgtool-args` | the `imgtool sign` arguments of that build, without `--key`, one per line |
| `zephyr-ha-led-vX.Y.Z.dev-signed.bin` | the same payload signed with MCUboot's dev key (bench boards) |
| `mcuboot-vX.Y.Z.bin`, `mcuboot-dev-vX.Y.Z.bin` | MCUboot trusting `home-fw-signing-a` (production) / the dev key (bench) |
| `sbom-vX.Y.Z.spdx.tar.gz`, `SHA256SUMS` | SBOM, checksums |

CI checks that the dev-signed image has the production build's header and payload (only the
signature differs) and that the production MCUboot embeds exactly one key, the production key
(`scripts/check_mcuboot_key.py`). The owner then runs `scripts/sign_release.py vX.Y.Z` (needs `gh`, the
venv's `imgtool` and KeePassXC): it checks the assets against `SHA256SUMS`, exports the key
from KeePassXC into `/dev/shm` (tmpfs only, removed on every exit path, no core dumps),
checks it against
`keys/home-fw-signing-a.pub.pem`, signs, verifies, compares the payload with the dev-signed
image, uploads `zephyr-ha-led-vX.Y.Z.signed.bin` and publishes the draft after a y/N question.
`--dry-run` signs and verifies locally and uploads nothing. Home Assistant reads
`releases/latest`, which skips drafts: Nodes see a release only once it is signed and
published.

### From 0.x to 1.x: reflash MCUboot over USB

1.0.0 replaced MCUboot's RSA development key with the production key `home-fw-signing-a`
(ECDSA P-256). A 0.x MCUboot refuses 1.x images and a 1.x MCUboot refuses 0.x images, so FOTA
cannot cross that line: each board needs MCUboot and the app over USB once. Settings (the
`storage` partition) stay. Order for the 1.0.0 release:

1. `scripts/sign_release.py v1.0.0` and answer **N** at the publish question: the draft now
   holds the owner-signed image, Home Assistant still sees nothing.
2. Take the files from the draft:
   `gh release download v1.0.0 -p 'zephyr-ha-led-v1.0.0.signed.bin' -p 'mcuboot-v1.0.0.bin' -D zled-1.0.0`
   (`mcuboot-v1.0.0.bin`, not `mcuboot-dev-...`).
3. Move each board over USB (check the board first: `esptool read-mac`):

   ```sh
   esptool --chip esp32c6 --port /dev/ttyACM0 write-flash \
     0x0 zled-1.0.0/mcuboot-v1.0.0.bin 0x20000 zled-1.0.0/zephyr-ha-led-v1.0.0.signed.bin
   ```

   Optional: `esptool --chip esp32c6 --port /dev/ttyACM0 erase-region 0x1e0000 0x1c0000`
   clears slot 1, which may still hold an old 0.x image (it would never boot under the new
   MCUboot, it only wastes the slot). Never `erase-flash`: it wipes the settings.
4. When both boards run 1.0.0: `gh release edit v1.0.0 --draft=false`. After that, updates
   go over FOTA again.

A board still on 0.x that gets **Install** for 1.x (HA, `node fota`) is refused harmlessly:
its MCUboot does not accept the image signature, erases slot 1 and keeps booting the running
0.x image.

### No downgrades

MCUboot is built with `MCUBOOT_DOWNGRADE_PREVENTION` (the Node core's sysbuild defaults): it erases an
image in slot 1 older than the running one and keeps booting the current image. Same
version passes (re-install); reverting a failed test boot still works. HTTP FOTA checks the
version in the image header first and refuses older images without a reboot. The bootloader
changes only over USB (`west flash`, `esptool`): FOTA updates the app, not MCUboot.

The UART console is on the CH343 USB port, 115200 baud.

## Setup (phone or laptop)

With no Wi-Fi network stored (first boot, factory reset) the device opens an **open**
access point `zled-<last 6 of the device ID>`:

1. Join it; the phone shows the configuration page (captive portal). If it does not,
   open `http://192.168.4.1/`.
2. Fill in your Wi-Fi network and password, the MQTT broker and an **admin password**
   (at least 8 characters; it protects the page later), then **Save and restart**.
3. The device joins your network. Without a saved configuration it reboots after 15 min
   and opens the access point again.

The access point is open, so anyone nearby can configure the device while it is up: set it
up right away. Clients on the access point (talking to 192.168.4.1) get the page without a
password only while no admin password is set; once one is, they log in like everyone else.

## Configuration page

On your network the same page is at `http://zled-<mac>.local/` (or the device's address),
user `admin` and the admin password. Tabs: Status (network, signal, uptime, last reset,
time), Wi-Fi, MQTT, Light, Relays, Sensor, Time, Firmware, Access. It shows every setting below; passwords are never
shown, an empty password field keeps the stored one. Saving checks all values first,
stores them and restarts the device. The open tab is in the address (`#light`), so a
reload or a save comes back to it. The page then asks the device every 2 s whether it
is back (`/alive`, a random ID per boot, open) and returns to the settings when it is;
after 30 s it says the restart takes long, after 90 s to check the device (power, Wi-Fi,
the saved settings; with a wrong network it opens its setup access point).

The page is off until an admin password exists: set one in setup mode or in the shell with
`node web pass <password>`. `node web token [new|off]` manages the HTTP API token. `node web setup` opens the setup access point without erasing anything.
HTTP is plain text: the password crosses your LAN unencrypted.
Saving only works from the page itself (a per-boot token and an `Origin` check stop other
web sites from posting it through your logged-in browser), and five wrong passwords pause
logins for a minute.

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
settings write string app/led_pin 8          # LED data pin: 8 (board LED), 22, 0-3, 10, 11, 23
settings write string app/led_count 1        # LEDs on the data pin, 1 = a single LED
settings write string app/fx_speed 100       # effect speed, 10-400 %
settings write string app/fx_reverse 0       # 1 = effects run from the other end
settings write string app/th_interval 30     # climate read interval, 10-3600 s
settings write string app/t_offset 0         # added to the temperature, tenths of °C (-15 = -1.5)
settings write string app/h_offset 0         # added to the humidity, tenths of %RH
settings write string app/ntp pool.ntp.org  # asked when DHCP offers no NTP server; empty = none
settings write string app/tz CET-1CEST,M3.5.0,M10.5.0/3   # POSIX TZ string
settings write string app/led_boot last      # off | on | last
settings write string app/relay1_boot off    # per relay, 1..4
settings write string app/relay1_auto 0      # auto-off seconds, 0 = never
kernel reboot cold
```

Defaults: the Node core's Kconfig (`CONFIG_NODE_*`, zled's values in `prj.conf`: broker
`homeassistant.local`, port 1883, prefix `zled`, discovery prefix `homeassistant`) and
`src/app.h` (max brightness 100 %, default fade 500 ms, 1 LED on GPIO8). `node config list`
shows every setting, `node config set <key> <value>` checks, stores and applies one.

LED test: `led count 60`, `led rgb 255 0 0`, `led rgb 0 0 255 2000` (2 s fade), `led bri 64`, `led fx rainbow`,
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
A relay restored on at boot starts its auto-off timer again.
`led boot` shows it, `led boot off` sets and stores it (in HA: **Power-on behavior**, in
the device's configuration); `relay boot` lists all,
`relay boot 2 last` sets relay 2. The light fades in at boot with the default fade.

### Relay timers

Auto-off: a relay switched on (from HA, the shell or at boot) turns itself off after its
auto-off time, counted on the device, so it works without HA. HA shows it as "Relay <n>
auto-off" (seconds, 0 = never, max 86400) under the device's configuration;
`relay auto` lists them, `relay auto 2 1800` sets and stores relay 2's.
Switching on again restarts the timer.

One-shot: `relay 2 on 600` switches relay 2 on for 10 minutes, whatever its auto-off.

### BOOT button

| Press | Action |
|---|---|
| short (< 1 s) | toggle the light |
| hold 10 s | factory reset: the light turns red, the settings partition (Wi-Fi, MQTT, admin password, saved state) is erased, reboot into setup mode |

### Watchdog

A task watchdog watches the system work queue (LED, Wi-Fi, saves, button; 10 s) and the MQTT
thread (5 min, DNS and TCP connects can be slow), backed by the chip's hardware watchdog. A
starving task reboots the device; "Last reset" in HA then reads `watchdog: <task>`.
`node diag hang` blocks the work queue to try it.

### Diagnostics

The device publishes `zled/<id>/diag` on connect and every minute; HA shows it as diagnostic
sensors on the device page: Wi-Fi signal (dBm), Wi-Fi network, IP address, Uptime, Last time sync and Last reset
(`power-on`, `software`, `watchdog`, `brownout`, ...). Uptimes that keep starting over, or a reset
reason other than `software` / `power-on`, point at crashes or power trouble; a signal below
about -75 dBm explains flaky FOTA. `node diag` in the shell prints the same JSON.

HA also gets a **Restart** button (device configuration) and a **Firmware** update entity:
installed version and install progress from `zled/<id>/version`, latest from the retained
`zled/latest`, and the Node core's version as an attribute (`node_core`).

### Update from Home Assistant

**Install** on the Firmware entity makes the device download `app/fw_url` over plain HTTP,
write it to slot 1 and reboot into it; HA shows the progress. The device does no TLS (no CA
certificates to age, no clock needed): HA fetches the release from GitHub and serves it
from `/config/www` as `/local/`. MCUboot checks the image signature either way.

1. On the device, point it at HA (stored; the default is `homeassistant.local:8123`):

   ```
   fota url http://homeassistant.home.arpa:8123/local/zled/zephyr-ha-led.signed.bin
   ```

2. In HA: create `/config/www` (restart HA if it didn't exist; `/local/` is served only
   then) and add the **Downloader** integration with download folder `www`.
3. Add the release check (`configuration.yaml` + an automation). It downloads the release
   asset `zephyr-ha-led-v<version>.signed.bin` to `/config/www/zled/` and only then publishes
   the version, so Install never fetches a missing file:

```yaml
# configuration.yaml
rest_command:
  zled_latest_release:
    url: https://api.github.com/repos/grzegorz-grzeda/zephyr-ha-led/releases/latest

# automation
alias: zled latest release
mode: single
triggers:
  - trigger: homeassistant
    event: start
  - trigger: time_pattern
    hours: /6
actions:
  - action: rest_command.zled_latest_release
    response_variable: rel
  - variables:
      ver: "{{ rel.content.tag_name | replace('v', '') }}"
  - condition: template
    # skip when this release is already downloaded and published
    value_template: >-
      {{ rel.status == 200 and
         ver != state_attr('update.zled_<id>_firmware', 'latest_version') }}
  - action: downloader.download_file
    data:
      url: "https://github.com/grzegorz-grzeda/zephyr-ha-led/releases/download/v{{ ver }}/zephyr-ha-led-v{{ ver }}.signed.bin"
      subdir: zled
      filename: zephyr-ha-led.signed.bin
      overwrite: true
  - wait_for_trigger:
      - trigger: event
        event_type: downloader_download_completed
    timeout: "00:05:00"
    continue_on_timeout: false
  - action: mqtt.publish
    data:
      topic: zled/latest
      retain: true
      payload: "{{ ver }}"
```

Without HA, `node fota http://<host>/<file>` in the shell does the same from any HTTP server
(`python3 -m http.server`). A failed download (HTTP error, timeout, short file: the image
is checked against `Content-Length` and its own header) leaves the running image alone. The whole update takes about 20 s download + 25 s swap.

### Effects and transitions

HA shows an Effect list on the light. The device renders them itself (about 33 frames/s),
so they stay smooth without MQTT traffic. Pick None to stop an effect.

| Effect | What it does | Color |
|---|---|---|
| Rainbow | hue wheel spread along the strip, turning | own |
| Breathe | slow fade up and down | light's |
| Chase | a dot with a short tail runs along; blinks on one LED | light's |
| Fire | flickering flames | own |
| Candle | calm warm flicker | own |
| Strobe | short flashes | light's |
| Twinkle | dim base, random LEDs sparkle and fade | light's |
| Comet | a head runs along the strip, wraps, fraying tail behind | light's |
| Theater | every third LED lit, marching along (theatre marquee) | light's |
| Scanner | a dot sweeps back and forth with a short tail | light's |
| Wipe | fills from the start, holds, clears from the start | light's |
| Meteor rain | meteors fall along the strip, tails decay unevenly | light's |
| Color cycle | the whole strip through the hue wheel, ~8 s a turn | own |
| Aurora | green, blue and violet waves drifting both ways | own |
| Gradient | static: the light's color to its complement along the strip | light's |
| Lava | slow red and orange blobs | own |
| Sunrise | deep red to warm white over 10 min, then holds | own |
| Sunset | the reverse over 10 min, then the light turns off | own |
| Police | red half, then blue half, two flashes each | own |
| Sparkle | the light's color with short white glints | light's |
| Heartbeat | lub-dub pulse, about 55 a minute | light's |
| Progress | a bar as long as the progress (0-100 %), the edge LED partly lit; slides to new values | light's |

Effects that move need a strip; on the board's single LED most of them reduce to a blink or
a pulse. Brightness applies to all of them.

**Effect speed** (`app/fx_speed`, 10-400 %, default 100) scales every effect's clock:
200 % runs twice as fast, Sunrise and Sunset then take 5 min. **Effect reverse**
(`app/fx_reverse`) runs them from the other end of the strip. Both are in Home Assistant
(Effect speed, Effect reverse, under the device's configuration), on the configuration page
(Light tab) and in the shell: `led speed 150`, `led reverse on`. Changes apply at once and
are stored. Turning the light on, or picking an effect, starts the effect over, so a
Sunrise automation starts from dark.

The shell takes names with a space in quotes: `led fx "Meteor rain"`.

### Progress bar

Progress lights the share of the strip that matches a percentage, in the light's color
and brightness: 30 % of 8 LEDs is two full LEDs and a third at 40 %, so the bar grows
smoothly, not in eighths. A new value slides there over 0.4 s. Below 100 % the LED at
the bar's end pulses slowly (running); at 100 % the whole bar is steady (done), so 99 % and
100 % look different. Effect reverse fills from
the other end; on the board's single LED the progress is its level.

Set it with `"progress"` in the light's JSON (MQTT `set` or the HTTP API), the Progress
slider in HA or `led progress 42.5`. A progress value selects the Progress effect and
turns the light on; pick another effect to leave it. The value is stored with the light.

```yaml
action: number.set_value
target: {entity_id: number.zled_404cca57c89c_progress}
data: {value: 42}
```

`transition` (seconds, fractions allowed) fades color and brightness, also on/off. Without
it (UI clicks, shell commands without `[ms]`) the default fade applies: `app/fade_ms`,
`led fade` shows it, `led fade 1000` sets and stores it, `led fade 0` turns it off.
An explicit `transition: 0` is always instant.

`flash: short` (2 s) or `flash: long` (10 s) blinks the command's color and brightness
(white if none), twice a second, then the light shows as before: a flash changes nothing,
the rest of that command is not applied, and any other command ends it early. HA's
**Identify** button blinks white for 2 s, and so does **Identify** on the configuration
page (Status tab: nothing saved, no restart, the page stays as it is); in the shell `led flash [short|long]` blinks
the light's own color.

```yaml
action: light.turn_on
target: {entity_id: light.zled_404cca57c89c}
data: {flash: long, rgb_color: [255, 0, 0]}
```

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
`led max` shows it, `led max 40` sets and stores it and applies it at once; in HA it is
**Maximum output** (device configuration).
Because the eye is not linear, a 30 % cap still looks like about half of full brightness;
HA's 100 % then gives 30 % of the current. A lit LED never rounds down to dark.

## MQTT topics

`<id>` is the chip's hardware ID (Wi-Fi MAC, lowercase hex).

| Topic | Direction | Payload |
|---|---|---|
| `homeassistant/light/zled_<id>/config` | out, retained | HA discovery |
| `zled/<id>/status` | out, retained, LWT | `online` / `offline` |
| `zled/<id>/state` | out, retained | `{"state":"ON","color_mode":"rgb","brightness":255,"color":{"r":255,"g":0,"b":0},"effect":"None","progress":0}` |
| `zled/<id>/set` | in | same JSON, any subset of fields, plus `"transition":1.5` and `"flash":"short"`/`"long"`; `"state"` also `TOGGLE` |
| `homeassistant/number/zled_<id>_progress/config` | out, retained | HA discovery (Progress slider, value from `state`) |
| `zled/<id>/progress/set` | in | `0`-`100`: the Progress effect at that value |
| `homeassistant/switch/zled_<id>_relay<n>/config` | out, retained | HA discovery, n = 1..4 |
| `zled/<id>/relay/<n>/state` | out, retained | `ON` / `OFF` |
| `zled/<id>/relay/<n>/set` | in | `ON` / `OFF` |
| `homeassistant/sensor/zled_<id>_<key>/config` | out, retained | HA discovery, key = `rssi`, `ssid`, `ip`, `uptime`, `reset`, `synced` (last time sync) |
| `homeassistant/number/zled_<id>_relay<n>_auto/config` | out, retained | HA discovery |
| `zled/<id>/relay/<n>/auto` | out, retained | auto-off seconds, `0` = never |
| `zled/<id>/relay/<n>/auto/set` | in | seconds |
| `homeassistant/update/zled_<id>/config` | out, retained | HA discovery |
| `zled/<id>/version` | out, retained | `{"installed_version":"0.8.0","in_progress":false}`, during FOTA `"in_progress":true,"update_percentage":40` |
| `homeassistant/number/zled_<id>_fx_speed/config` | out, retained | HA discovery |
| `zled/<id>/fx/speed` | out, retained | effect speed in %, `10`-`400` |
| `zled/<id>/fx/speed/set` | in | percent |
| `homeassistant/switch/zled_<id>_fx_reverse/config` | out, retained | HA discovery |
| `zled/<id>/fx/reverse` | out, retained | `ON` / `OFF` |
| `zled/<id>/fx/reverse/set` | in | `ON` / `OFF` |
| `homeassistant/select/zled_<id>_boot/config` | out, retained | HA discovery |
| `zled/<id>/boot` | out, retained | light at power-on: `off` / `on` / `last` |
| `zled/<id>/boot/set` | in | `off` / `on` / `last` |
| `homeassistant/number/zled_<id>_max/config` | out, retained | HA discovery |
| `zled/<id>/max` | out, retained | output cap in %, `1`-`100` |
| `zled/<id>/max/set` | in | percent |
| `homeassistant/button/zled_<id>_identify/config` | out, retained | HA discovery |
| `zled/<id>/identify` | in | `PRESS`: blink white for 2 s |
| `homeassistant/sensor/zled_<id>_{temperature,humidity}/config` | out, retained | HA discovery, only with an SHT3x or AHT20 |
| `homeassistant/sensor/zled_<id>_pressure/config` | out, retained | HA discovery, only with a BMP280 |
| `zled/<id>/climate` | out, retained | `{"temperature":21.4,"humidity":45.2,"pressure":1013.2}` (the readings there are), every read interval |
| `zled/<id>/update/install` | in | `install`: HTTP FOTA from `app/fw_url` |
| `zled/latest` | in (HA), retained | latest release, e.g. `0.7.0` |
| `homeassistant/button/zled_<id>_restart/config` | out, retained | HA discovery |
| `zled/<id>/restart` | in | `PRESS`: reboot |
| `zled/<id>/diag` | out, every minute | `{"rssi":-77,"ssid":"...","channel":10,"ip":"10.0.20.45","uptime":3600,"reset":"power-on","time":"2026-12-08 21:16:10 CET","synced":"2026-12-08T21:16:10+01:00"}` |

The device appears in HA automatically (MQTT integration, discovery on).

A planned restart (HA's Restart, Save and restart, FOTA, SMP `os reset`, factory reset)
publishes `offline` on `status` before it reboots, so HA shows the device unavailable at
once; a crash or power cut is caught by the LWT after the broker's keep-alive timeout.
The shell's `kernel reboot` skips this.

## HTTP API

The light over plain HTTP, for scripts on a laptop: a build's progress, red or green for
a failed or passed job. Every change reaches Home Assistant at once, like one from HA.

Make a token on the configuration page (Access tab, **New token**) or in the shell
(`node web token new`). It is shown once; a new one replaces it, **Turn off** (`node web token off`)
removes it and turns the API off. Without a token the API answers 403.

| Request | Body | Answer |
|---|---|---|
| `GET /api/light` | | the state JSON |
| `POST /api/light` | the JSON of `zled/<id>/set`, any subset, plus `"progress"` | the new state JSON |

Errors: 401 without the right token (five wrong ones pause the API for a minute), 400 with
`{"error":"..."}` for a bad command (nothing changes), 413 for a body over 512 bytes.

```bash
Z=http://zled-404cca57c89c.local/api/light; A="Authorization: Bearer $ZLED_TOKEN"
curl -H "$A" -d '{"progress":0,"color":{"r":0,"g":80,"b":255}}' $Z    # start a blue bar
curl -H "$A" -d '{"progress":42.5}' $Z                                 # move it
curl -H "$A" -d '{"effect":"None","color":{"r":0,"g":255,"b":0}}' $Z   # passed: green
curl -H "$A" -d '{"effect":"Breathe","color":{"r":255,"g":0,"b":0}}' $Z # failed: red
curl -H "$A" -d '{"state":"OFF"}' $Z
curl -H "$A" $Z                                                        # state
```

```bash
# Run a command, then show pass (green) or fail (red).
zled() { curl -s -o /dev/null -H "Authorization: Bearer $ZLED_TOKEN" -d "$1" http://zled-404cca57c89c.local/api/light; }
make && zled '{"effect":"None","color":{"r":0,"g":255,"b":0}}' || zled '{"effect":"None","color":{"r":255,"g":0,"b":0}}'
```

To try it all at once (state, 401, 400, a progress bar, pass and fail, off):

```bash
read -rs ZLED_TOKEN && export ZLED_TOKEN
scripts/zled-test.sh zled-404cca57c89c.local
```

HTTP is plain text: the token crosses your LAN unencrypted, like the admin password.

## FOTA from a PC (SMP/UDP)

With [smpmgr](https://github.com/intercreate/smpmgr) (`pip install smpmgr`). The image must be
signed for the board's MCUboot: the bench variant's `zephyr.signed.bin` for a bench board, the
release's owner-signed `zephyr-ha-led-vX.Y.Z.signed.bin` for a production Node.

```sh
IMG=apps/zephyr-ha-led/build-dev/zephyr-ha-led/zephyr/zephyr.signed.bin   # bench board
# IMG=zephyr-ha-led-vX.Y.Z.signed.bin                                    # production Node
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

MCUboot swaps to the new image (about 25 s before the app starts). The app confirms it once
it has connected to the MQTT broker. If it doesn't within 5 minutes, or crashes before, it
reboots and MCUboot goes back to the old one. The old image keeps the saved settings.

## Settings over SMP

A board without USB takes settings over SMP too, write only and only keys that hold no
secret: `host`, `port`, `user`, `prefix`, `discovery`, `max_bri`, `fade_ms`, `led_count`,
`led_pin`, `fx_speed`, `fx_reverse`, `th_interval`, `t_offset`, `h_offset`, `led_boot`,
`relay<n>_boot`, `relay<n>_auto`, `fw_url`, `ntp`, `tz`. Passwords, the API token, Wi-Fi
and every read are refused, so nothing secret leaves the device. A write is checked like
on the page, stored and applied at once; `host`, `port`, `user`, `prefix` and `discovery`
apply after a restart (`--reset`). The script is the Node core's (`scripts/` there):

```sh
smp_setting.py 10.0.20.49 led_pin 22
```

SMP has no authentication (ISSUE-0005): anyone who can reach it can already upload an
image, so this adds no new access, only an easier one.

## Pins (nanoESP32-C6)

| GPIO | Use |
|---|---|
| 8 | on-board WS2812: the LED data pin by default |
| 9 | BOOT button (strapping pin, input after boot) |
| 18, 19, 20, 21 | Relay 1-4 (SSR inputs, active high, 3.3 V) |
| 22 | WS2812 strip data (pin "22"), when chosen as the data pin; strip 5 V and GND to the board's 5V and GND or its own supply |
| 0, 1, 2, 3, 10, 11, 23 | other choices for the LED data pin |
| 6, 7 | I2C0 SDA, SCL: optional climate sensors (SHT3x, AHT20, BMP280) |
| 16, 17 | UART0 console (CH343) |

Relays avoid strapping (4, 5, 8, 9, 15), JTAG (4-7), USB (12, 13), UART0 (16, 17),
flash (24-30) pins, and the board DTS's SPI2/I2C0 pins (2, 6, 7, 10).

Relays are off at boot and after every reset, unless their boot policy says otherwise. Between reset and `relay_init` the pins are
inputs: add a 10 kΩ pull-down per SSR input so a floating pin never switches a load.
An SSR's input LED needs a few mA; check that the GPIO (about 20 mA max) can drive it,
or use a transistor. Mains wiring is at your own risk.

## LED strip

The WS2812 data goes to one pin, `app/led_pin`: GPIO8, the board's LED, by default.
Wire the strip's data to pin **22** (or another free pin), 5 V and GND to the board's 5V
and GND, then choose the pin and set the length:

- page: Light tab, **Data pin** and **Number of LEDs**, or
- shell: `led pin 22`, `led count 60` (stored, applied at once).

The choices are GPIO8 (board LED), 22 (strip connector), 0, 1, 2, 3, 10, 11 and 23: no
strapping, I2C, USB, UART, relay or flash pins. Only the chosen pin gets the data; the
board's LED stays dark with a strip on another pin. On a change, the LEDs on the old pin
get a black frame first (WS2812s keep their last color).

Effects spread over the set length; pixels
past it stay dark. Up to 300 LEDs (`chain-length` in
`boards/esp32c6_devkitc_esp32c6_hpcore.overlay`, `LED_COUNT_MAX` in `src/app.h`); color
order is in `color-mapping` (GRB for WS2812B).

Power: a WS2812B draws up to 60 mA at full white, 60 LEDs about 3.6 A, far more than
USB gives. Cap the output (**Maximum output**, `led max 20`) or feed the strip from its
own 5 V supply with the grounds joined. Do not wire a strip to pin 9: it is the BOOT
button and a strapping pin.

## Temperature, humidity and pressure

Optional sensors on I2C, looked for at boot:

- temperature and humidity: a Sensirion SHT3x (SHT30/31/35 breakout, 0x44 or 0x45) or an
  Aosong AHT20 (0x38); with both, the SHT3x is used;
- pressure: a Bosch BMP280 (0x76 or 0x77).

The common AHT20 + BMP280 board carries both on one bus. Wiring, for any of them:

| Sensor | Board |
|---|---|
| VIN / VCC | 3V3 |
| GND | GND |
| SDA | GPIO6 |
| SCL | GPIO7 |

The firmware tries every address above. Most breakouts carry pull-up resistors; a bare
sensor needs 4.7 kΩ from SDA and SCL to 3V3. Sensors are looked for **at boot**: connect
them, then restart. The Sensor tab names the chips found.

With a temperature/humidity sensor, Home Assistant gets **Temperature** and **Humidity** on
the device; with a BMP280 also **Pressure** (hPa, absolute station pressure; sea-level
pressure is left to HA). The Status tab shows the readings. They are read every
`app/th_interval` seconds (default 30) in single-shot (BMP280: forced) mode, so the sensors
do not warm themselves; the BMP280's own temperature is not used. A sensor close to the board reads warm: keep it a few
centimetres away on wires, and set **offsets** (Sensor tab, or `climate offset -1.5 0`),
added to every temperature/humidity reading (pressure has none). Shell: `climate`
(readings), `climate interval 60`, `climate offset [<°C> <%RH>]`. Without a sensor nothing
changes: no entities; without an AHT20 its driver logs one init error at boot.

## Clock

The board has no battery-backed clock, so after every boot the time is unknown until the
first SNTP sync, a few seconds after Wi-Fi comes up. It asks the NTP server the router
offers by DHCP (option 42) first, then `app/ntp` (default `pool.ntp.org`, every address
it resolves to in turn), and syncs again every hour; failures retry after 30 s, backing off
to 15 min.

Local time comes from `app/tz`, a POSIX TZ string with the daylight-saving rule
(default `CET-1CEST,M3.5.0,M10.5.0/3`, Central Europe; `GMT0BST,M3.5.0/1,M10.5.0` UK,
`EET-2EEST,M3.5.0/3,M10.5.0/4`, `UTC0`). Set both on the **Time** tab or in the shell:
`node clock` (time, last sync), `node clock sync`, `node clock server [host|-]` (`-` = the
router's only), `node clock tz [TZ]`. The Status tab shows the time; Home Assistant gets a
**Last time sync** diagnostic sensor, and `node diag` carries `"time"` and `"synced"` (both `null` before the
first sync). Console log lines carry the UTC date and time (`1970-01-01` until the sync).

## License

Apache-2.0
