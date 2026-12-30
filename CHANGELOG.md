# Changelog

All notable changes follow [Keep a Changelog](https://keepachangelog.com/) and
[SemVer](https://semver.org/).

## [Unreleased]

## [1.1.0] - 2026-12-30

Released at the owner's request. Checked on iot-06 as 1.1.0-rc.2: it boots, connects to Wi-Fi
and MQTT, and the image is confirmed, with one Stored network and no climate module fitted. Not
yet checked on a board: the AHT20 and BMP280 sensors, Wi-Fi roaming with 2 or more networks, and
the Node core's MQTT reconnect fix. It installs over 1.1.0-rc.N (same MCUboot version 1.1.0+0).

### Added

- **AHT20 and BMP280 climate sensors** (SPEC-0002): **Pressure** in HA when a BMP280 is fitted;
  details under 1.1.0-rc.1.
- **Up to 4 Wi-Fi networks with roaming** (Node core v0.3.0, its SPEC-0003): they are edited on
  the Wi-Fi tab, with a scan list and Roaming settings. With 0 or 1 network the Node behaves as
  before. No new HA entities.
- The Relays tab names each relay's output pin.

### Changed

- **Node core v0.3.0** (was v0.1.1, 1.0.0's).

### Fixed

- From Node core v0.3.0: MQTT reconnects after a short Wi-Fi drop even if the network-up event
  was lost (iot-11 stayed off MQTT for 3 h on 2026-12-30), and ends a session when the broker
  stops answering pings.

## [1.1.0-rc.2] - 2026-12-30

Release candidate for the bench check of the Node core's multi-network Wi-Fi (its SPEC-0003,
ISSUE-0016) on iot-06: a GitHub pre-release, so Home Assistant does not offer it; install over SMP
or USB.

### Changed

- **Node core v0.3.0-rc.1** (was v0.1.1): up to 4 Wi-Fi networks, edited on the Wi-Fi tab; with
  2 or more the Node connects to the strongest and switches when the signal stays weak (settings
  in the Roaming card, under `node/`); a "Visible networks" card with a Scan button; Setup mode
  scans before its AP comes up; an "Access points" table on the Status tab; diagnostics add
  `"bssid"` and `"networks"`. With 0 or 1 network the Node behaves as before. No new HA entities.

### Added

- The configuration page's Relays tab names each relay's output ("Output GPIO18, active high."),
  taken from the devicetree's `relay-gpios`.

## [1.1.0-rc.1] - 2026-12-30

Release candidate for the bench check of SPEC-0002 on iot-06: a GitHub pre-release, so Home
Assistant does not offer it; install over SMP or USB. Its MCUboot version is 1.1.0+0, the same as
1.1.0's (MCUboot has no pre-release field), so 1.1.0 installs over it.

### Added

- **AHT20 and BMP280 climate sensors** (SPEC-0002, ISSUE-0007), e.g. the common AHT20 + BMP280
  board, on the same I2C pins (GPIO6/7), found at boot. Temperature and humidity come from an
  SHT3x if fitted, else the AHT20 (same entities and `unique_id`s); a BMP280 adds the
  **Pressure** sensor in HA (`zled_<id>_pressure`, hPa) and `"pressure"` in
  `zled/<id>/climate` and the diagnostics. The Sensor tab and `climate` name the chips found.
- **Pre-release tags** (`vX.Y.Z-rc.N`, `EXTRAVERSION` in `VERSION`): CI checks the tag against the
  full version and creates the draft as a GitHub pre-release; `scripts/sign_release.py` accepts
  them, refuses one not marked pre-release, and checks the imgtool `--version` against `X.Y.Z`.

## [1.0.0] - 2026-12-22

### Changed

- **Breaking: MCUboot now trusts only the production key `home-fw-signing-a`** (ECDSA P-256,
  home-network ADR-0007/ADR-0009) instead of MCUboot's RSA-2048 development key; ECDSA and
  downgrade prevention come from the Node core's sysbuild defaults. A 0.x MCUboot refuses 1.x
  images and a 1.x MCUboot refuses 0.x images: move each board once over USB
  (`mcuboot-v1.0.0.bin` at 0x0, the signed app at 0x20000; README, "From 0.x to 1.x").
  Settings stay.
- Releases are signed by the owner, not by CI. A tag makes a **draft** release with the
  unsigned app (`zephyr-ha-led-vX.Y.Z.bin`), the `imgtool sign` arguments of its build
  (`.imgtool-args`), the same app signed with MCUboot's ECDSA dev key (`.dev-signed.bin`), the
  production and dev MCUboot (`mcuboot-vX.Y.Z.bin`, `mcuboot-dev-vX.Y.Z.bin`), the SBOM and
  `SHA256SUMS`. `scripts/sign_release.py vX.Y.Z` (key from KeePassXC, held in `/dev/shm` only
  while signing) adds `zephyr-ha-led-vX.Y.Z.signed.bin` and publishes. Home Assistant sees a
  release only once it is published.

### Added

- Dev/bench build variant `sysbuild-dev.conf` (MCUboot's ECDSA dev key), built by CI.
- `zephyr/zephyr.imgtool-args` in every build: the imgtool arguments of `zephyr.signed.bin`.
- `scripts/mcuboot_image.py same-payload`: CI check that two images differ only in the
  signature. `scripts/check_mcuboot_key.py`: CI check that the production MCUboot embeds
  exactly one key, the production key. Tests of the signing scripts (`scripts/tests`, CI job
  `scripts`, imgtool pinned with hashes in `scripts/tests/requirements.txt`).

## [0.21.1] - 2026-12-20

### Fixed

- An empty `ntp`, `user` or `fw_url` setting keeps "" after a restart instead of going back to its default (g2labs-zephyr-node-core v0.1.1, ISSUE-0012). The value is stored as one NUL byte; 0.20.x reads it as "", 0.21.0 keeps the default.

## [0.21.0] - 2026-12-19

### Changed

- zled runs on the G2Labs Node core, the Zephyr module
  [g2labs-zephyr-node-core](https://github.com/grzegorz-grzeda/g2labs-zephyr-node-core)
  (`west.yml` pins its `v0.1.0` tag; `list(APPEND SNIPPET node-core)`).
  The module now owns the settings handler, Wi-Fi and setup mode, the configuration page, HTTP
  and SMP FOTA, settings over SMP, the clock, the task watchdog, diagnostics, the BOOT
  button's factory reset, the MQTT client and the Home Assistant base entities. zled keeps the
  light, effects, relays, climate sensor and boot policies, and declares its settings
  (`src/fields.c`), Home Assistant entities and topics (`src/ha.c`) and page hooks
  (`src/web_app.c`) as tables. Settings keys and stored values, topics, `unique_id`s, the
  mDNS name, the setup AP name and the page's tabs stay as they were: no reconfiguration.
- Home Assistant: the **Firmware** update entity gains attributes
  (`json_attributes_topic`/`json_attributes_template`) with the Node core's version
  (`node_core`); every other Discovery payload is unchanged.
- Setup mode is stricter: once an admin password is set, clients on the setup access point
  must log in too (before, the page was open to them); a client counts as on the access point
  only when it talks to `192.168.4.1`.
- Settings over SMP apply at once (checked like on the page, stored, then applied); before,
  they were stored raw and applied after a restart. `host`, `port`, `user`, `prefix` and
  `discovery` still apply after a restart. Settings from Home Assistant and the shell
  (`led max`, `relay auto`, ...) go through the same checks and hooks.
- HTTP FOTA checks a downloaded image against `Content-Length` and the image's own size
  before it is marked for test.
- MQTT reconnects with back-off (5, 10, 20, 40, 60 s; before, a fixed 5 s). Number
  commands from Home Assistant with a fraction (`"150.5"`) are refused instead of truncated.
- Diagnostics carry `"app"` and `"node"` versions and `"devkey":true`: images are still
  signed with MCUboot's RSA-2048 development key, on purpose. MCUboot on the boards in the
  field (iot-06, iot-11) only boots images signed so (`SB_CONFIG_BOOT_SIGNATURE_TYPE_RSA=y`
  in `sysbuild.conf`; the Node core defaults to ECDSA P-256). The move to a product key needs
  a USB reflash of MCUboot: a later step.
- Shell: `clock`, `diag`, `fota` and `web` are gone; they are now `node clock`, `node diag`,
  `node fota` and `node web` (e.g. `web token new` is `node web token new`, `web pass` is
  `node web pass`, `diag hang` is `node diag hang`). `node config list|get|set` shows and sets
  every setting.
- Loading stored settings is stricter. A malformed value (stored by an old firmware or raw
  over SMP before this release, e.g. `abc` for `max_bri`, a minus sign on an unsigned number)
  is refused and the previous value (the default after a boot) stays; before, it was
  half-parsed (`abc` became 0, then clamped). A value of 8 or more characters (e.g.
  `00000300`) is now parsed and clamped; before, it was ignored.
- MQTT: the relays publisher republishes every relay's state and auto-off when any one
  changes (before, only the changed relay); the values are the same, retained.
- Start order: MQTT starts before the configuration page (before, the page first); both
  after Wi-Fi, as before.
- `led_pin` (page, shell, SMP): the data moves to the new pin while the value is checked,
  before it is stored; if the hardware refuses the pin, the change is refused and nothing is
  stored, as before. A page save that fails on another field after the pin check leaves the
  data on the new pin until the next restart, with the old pin still stored.
- Build: the `CONFIG_APP_*` Kconfig options are gone. The Node core's are `CONFIG_NODE_*`
  (zled's values in `prj.conf`); the LED and sensor defaults are in `src/app.h`.
  `sysbuild/mcuboot.conf` is gone: the Node core's sysbuild defaults give MCUboot the same
  downgrade prevention.
- `SECURITY.md` points flaws in the Node core to the module's `SECURITY.md`.

### Removed

- Code now in the Node core: `config.c`, `wifi.c`, `provision.c`, `web.c`, `form.c`, `tz.c`,
  `clock.c`, `diag.c`, `health.c`, `button.c`, `fota.c`, `fota_image.c`, `smp_hooks.c`,
  `mqtt_ha.c`, `sections-rom.ld`, `Kconfig`, `scripts/smp_setting.py` and
  `scripts/web_form.py` (the module ships both), and their unit tests (TZ with its glibc
  vectors and CI step, form, FOTA header): the module tests that code.

### Added

- Unit tests of zled on the Node core: its settings as Fields (keys, defaults, limits, load
  behaviour, SMP-writable keys), Home Assistant Discovery compared per topic with zled
  v0.20.1's, and the Light, Relays and Sensor tabs and the Identify card byte for byte.

## [0.20.1] - 2026-12-11

### Changed

- **Identify** on the configuration page moved from the Light tab to Status, under the
  device table.

## [0.20.0] - 2026-12-11

### Added

- Home Assistant: `flash` (`short` 2 s, `long` 10 s) blinks the command's color, then
  the light shows as before; also in the HTTP API and the shell (`led flash`).
- Home Assistant entities in the device's configuration: **Power-on behavior** (select:
  `off`, `on`, `last`), **Maximum output** (number, 1-100 %), **Identify** (button, blinks
  white for 2 s).
- **Identify** on the configuration page (Light tab, Status since 0.20.1): the same 2 s white blink, nothing
  saved, no restart; the page answers 204 and stays as it is.

### Changed

- `mqtt_ha_fx_changed()` is now `mqtt_ha_settings_changed()`: it also republishes the
  power-on policy and the output cap.

## [0.19.2] - 2026-12-11

### Added

- Unit tests on `native_sim` (`tests/unit`, ztest, run by twister in CI; a release now
  needs them green): POSIX TZ against glibc around every daylight-saving change of 15
  zones (1970, 2020-2031, 2099-2100), the progress bar, tenths parsing for the climate
  offsets, boot policies, the page's form parsing with its CSRF and Origin checks, the
  FOTA URL and image header (no downgrades), LED output math, color fades and every
  effect on 1 to 300 LEDs. They run under ASan and UBSan.

### Changed

- Pure logic moved out so the tests build it, with no behavior change:
  `climate_format`/`climate_parse_tenths` to `tenths.c`, boot policies to `policy.c`,
  form parsing and POST checks to `form.c`, FOTA URL and header check to
  `fota_image.c`, the effect engine to `led_fx.c` (its state in one `struct fx`).

## [0.19.1] - 2026-12-11

### Fixed

- **New token** on the Access tab turned the API off instead of making a token: the
  button's value was read after the form buffer was wiped.

### Added

- `scripts/zled-test.sh [host]`: tries the HTTP API with the token from `ZLED_TOKEN`.

## [0.19.0] - 2026-12-11

### Added

- Planned restarts tell Home Assistant first: `app_reboot()` publishes `offline`
  (retained) on `zled/<id>/status` and disconnects cleanly (a clean DISCONNECT skips the
  LWT), then reboots. Used by the HA Restart button, Save and restart, FOTA from HA,
  SMP `os reset` (hook), factory reset and the setup-mode timeout. The log is flushed
  before the reboot.
- The open tab is in the address (`#wifi`, `#light`, ...): a reload, a save or the
  token page's Back returns to it.

### Changed

- `smp_settings.c` is now `smp_hooks.c` (settings access and reset hooks).

## [0.18.0] - 2026-12-11

### Added

- Settings over SMP (MCUmgr settings group): writes of non-secret `app/` keys only,
  stored at once, applied after a restart; reads, passwords, the API token and Wi-Fi are
  refused. `scripts/smp_setting.py IP KEY VALUE [--reset]`.
- After Save and restart the page polls `/alive` (random ID per boot) every 2 s and goes
  back to the settings once the device is up; a note after 30 s, a warning to check the
  device after 90 s.

### Removed

- The one-time GPIO22 migration of 0.17.0 (both boards carry `app/led_pin`): without the
  setting the data pin is GPIO8, the board's LED.

## [0.17.0] - 2026-12-11

### Added

- LED data pin `app/led_pin`: GPIO8 (board LED, default), 22 (strip connector), 0, 1, 2,
  3, 10, 11 or 23; a drop-down on the Light tab, shell `led pin [n]`, applied at once
  (ADR-0006).

### Changed

- The data goes only to the chosen pin, no longer to GPIO8 and GPIO22 together: the
  board LED stays dark with a strip on another pin. A device updated with more than one
  LED set stores GPIO22 once, so its strip keeps working.

## [0.16.0] - 2026-12-11

### Added

- Progress effect: a bar in the light's color as long as the progress (0-100 %, one
  decimal); the LED at the bar's edge glows by the share it covers (30 % of 8 LEDs: two
  full, the third at 40 %). New values slide there over 0.4 s. Below 100 % the LED at the
  bar's end pulses, at 100 % the bar is steady, so nearly done and done differ. Pure math in `progress.c`,
  host-tested.
- `"progress"` in the light's JSON (MQTT `set`, HTTP API): selects Progress and turns the
  light on unless the command says otherwise; the state JSON carries it. HA number
  Progress (slider) on `zled/<id>/progress/set`; shell `led progress [0-100]`.
- HTTP API: `GET`/`POST /api/light` with `Authorization: Bearer <token>`, the same JSON as
  MQTT; changes reach HA at once. The token (128 random bits) is made on the Access tab
  (New token, shown once; Turn off) or with `web token new|off`; without one the API is
  off. Five wrong tokens pause the API for a minute.
- `"state":"TOGGLE"` in light commands.

### Changed

- Light commands with a bad value (unknown effect, state other than ON/OFF/TOGGLE,
  progress outside 0-100) are refused whole instead of applied in part.
- Configuration page: tabs wrap onto a second row instead of scrolling; a wider column;
  buttons inside cards are compact.

### Fixed

- HTTP header values longer than 31 characters were dropped (`HTTP_SERVER_MAX_HEADER_LEN`
  now 128), so admin passwords over about 12 characters could not log in.
- With a low output cap the bottom of the brightness range was off (duty rounded to 0);
  now rounded, and a lit LED keeps at least the lowest duty.

## [0.15.0] - 2026-12-08

### Added

- Wall clock: SNTP into the realtime clock once the station has an address, then hourly
  (retry 30 s doubling to 15 min). Server from DHCP option 42 first, then `app/ntp`
  (default `pool.ntp.org`, each resolved address in turn).
- Time zone `app/tz` as a POSIX TZ string with daylight-saving rules (default
  `CET-1CEST,M3.5.0,M10.5.0/3`), parsed on the device (`tz.c`, host-tested against glibc).
- Shell `clock`, `clock sync`, `clock server`, `clock tz`; Time tab on the configuration
  page; time on the Status tab; HA diagnostic sensor Last time sync (`synced`).

### Changed

- `diag` JSON carries `"time"` (local) and `"synced"` (ISO 8601), `null` before the first
  sync; it is republished right after the first sync.
- Console log timestamps are UTC date and time (`CONFIG_LOG_TIMESTAMP_USE_REALTIME`).
- Configuration form limits: 40 fields, 2 KiB body.

## [0.14.0] - 2026-12-08

### Added

- Optional Sensirion SHT3x temperature and humidity sensor on I2C0 (SDA GPIO6, SCL GPIO7,
  address 0x44 or 0x45, looked for at boot). Home Assistant Temperature and Humidity
  sensors (only with a sensor), `zled/<id>/climate`, Status tab values, Sensor tab with the
  read interval (`app/th_interval`, 10-3600 s) and offsets (`app/t_offset`, `app/h_offset`,
  tenths), shell `climate`.

### Changed

- Configuration page buffer 16 KiB; `diag` JSON carries the readings when there are any.

## [0.13.0] - 2026-12-08

### Added

- 14 effects, appended to the list (stored effect indices keep their meaning): Comet,
  Theater, Scanner, Wipe, Meteor rain, Color cycle, Aurora, Gradient, Lava, Sunrise (10 min
  to warm white), Sunset (10 min down, then off), Police, Sparkle, Heartbeat.
- Effect speed (`app/fx_speed`, 10-400 %) and effect reverse (`app/fx_reverse`): Home
  Assistant number and switch (`zled/<id>/fx/speed`, `zled/<id>/fx/reverse`), configuration
  page (Light tab), shell `led speed`, `led reverse`.
- Project docs: `CLAUDE.md`, `docs/` (architecture overview, ADR-0001..0005, development
  guide, product and history topics, SPEC-0001 production readiness with ISSUE-0001..0005),
  `SECURITY.md`, `.editorconfig`, `scripts/console.py`, `scripts/web_form.py`.

### Changed

- Effects run on their own clock scaled by the speed; turning the light on restarts the
  effect (Sunrise starts from dark).
- MQTT buffers enlarged for the longer effect list.
- CI: GitHub Actions pinned to commit SHAs; Dependabot keeps them current.

## [0.12.1] - 2026-12-08

### Changed

- mDNS answers carry a 120 s TTL (was Zephyr's 600 s): after a new DHCP address, other
  hosts' caches catch up within two minutes.

## [0.12.0] - 2026-12-08

### Added

- LED strip on GPIO22 (pin "22"): the WS2812 data goes to both the board's LED (GPIO8) and
  GPIO22, one build for boards with and without a strip.
- Number of LEDs as a setting (`app/led_count`, 1-300, default 1): shell `led count <n>`,
  configuration page (Light tab); applied at once, effects spread over it, pixels past it
  stay dark.

## [0.11.1] - 2026-12-08

### Security

- Configuration page: saving needs the per-boot token from the form and, from a browser, an
  `Origin`/`Referer` that is the device itself, so another web site cannot change settings
  through a browser that is logged in (CSRF).
- Five wrong admin passwords pause logins for a minute.
- Page responses forbid framing (clickjacking) and caching.

## [0.11.0] - 2026-12-08

### Added

- Configuration page: Status tab with device ID, firmware, network, signal, address, uptime
  and last reset.

### Changed

- Configuration page split into tabs (Status, Wi-Fi, MQTT, Light, Relays, Firmware, Access),
  new look with light and dark theme, hints under fields. A required field on a hidden tab
  opens its tab.

## [0.10.0] - 2026-12-08

### Added

- Setup mode: with no Wi-Fi network stored (first boot, factory reset) the device opens an open
  access point `zled-<id>` with DHCP and a catch-all DNS; phones show the configuration page as
  a captive portal. Reboots and tries again after 15 min without a saved configuration.
- Configuration page on port 80 with every setting (Wi-Fi, MQTT, light, relays, firmware URL).
  Passwords are write-only; values are checked before anything is stored; saving restarts.
- Admin password (`app/admin`, HTTP Basic, user `admin`) guards the page on the home network;
  the page is off until one is set. Shell: `web`, `web pass <password>`, `web setup`.

### Changed

- CI: actions bumped to Node 24 versions (checkout v7, setup-python v7, upload-artifact v7,
  download-artifact v8).
- CI: SBOM step drops the deprecated `west spdx --init` and the CMake re-run.

## [0.9.0] - 2026-12-08

### Added

- MCUboot downgrade prevention: an image older than the running one is erased from slot 1.
  Needs the new bootloader, flashed over USB once.
- HTTP FOTA reads the image header and refuses older versions before writing.
- CI/CD (GitHub Actions): build on push and PR; tag `v*` publishes a release with the signed
  app, MCUboot, an SPDX SBOM and `SHA256SUMS`.
- `west.yml`: the repo is a west manifest pinning Zephyr (`decee24b4fb`).

## [0.8.0] - 2026-12-08

### Added

- FOTA from Home Assistant: **Install** on the Firmware entity downloads `app/fw_url` over
  plain HTTP (HA serves the GitHub release from `/config/www`), writes slot 1, test-boots it;
  progress in the update entity. No TLS on the device.
- Shell `fota [url]` and `fota url [default]`; setting `app/fw_url` (`APP_FW_URL`).

### Changed

- `zled/<id>/version` is JSON (`installed_version`, `in_progress`, `update_percentage`).

## [0.7.0] - 2026-12-08

### Added

- BOOT button (GPIO9): short press toggles the light, 10 s hold erases the settings
  partition (factory reset) and reboots.
- Relay auto-off per relay (`app/relay<n>_auto`, shell `relay auto`, HA number entity) and
  one-shot `relay <n> on <seconds>` in the shell.
- Task watchdog on the system work queue and the MQTT thread, backed by the hardware
  watchdog; the starving task shows up in "Last reset" (`watchdog: <task>`). `diag hang` tests it.
- HA update entity (installed version vs. retained `zled/latest`, published by an HA
  automation from GitHub releases) and HA Restart button.
- Shell `diag`: the diagnostics JSON.

### Changed

- A new image is confirmed once it reaches the MQTT broker, not at boot; without that within
  5 minutes it reboots and MCUboot reverts to the previous image.

## [0.6.0] - 2026-12-08

### Added

- Diagnostic sensors in Home Assistant: Wi-Fi signal, Wi-Fi network, IP address, uptime and
  last reset cause, from `zled/<id>/diag` (on connect and every minute).
- Light and relay state survive reboots, power cuts and FOTA (`state/light`, `state/relays`,
  saved 3 s after the last change).
- Boot policy per output, `off` / `on` / `last`: `app/led_boot` (default `last`) and
  `app/relay<n>_boot` (default `off`); shell `led boot`, `relay boot`.

### Changed

- The light fades in at boot with the default fade.
- README: FOTA troubleshooting. Failed uploads come from Wi-Fi drops at weak RSSI, not
  from buffers. Use `--mtu 512` as a fallback.

## [0.5.0] - 2026-12-08

### Added

- Default transition for commands without one (HA UI clicks, shell): setting
  `app/fade_ms`, shell `led fade [ms]`, default 500 ms (`APP_LED_TRANSITION_MS`).

### Changed

- Colors fade through HSV, the short way round the hue wheel, instead of straight RGB.
- Gamma correction (2.2) on the LED output: dimming and fades look even. The brightness cap
  applies after it, on the physical output.

## [0.4.0] - 2026-12-08

### Added

- Effects rendered on the device: None, Rainbow, Breathe, Chase, Fire, Candle, Strobe,
  Twinkle; HA effect list via discovery; shell `led fx [name]`.
- Transitions: HA `transition` (seconds, fractions allowed) fades color and brightness,
  on and off included; shell `led rgb <r> <g> <b> [ms]`.

## [0.3.0] - 2026-12-08

### Added

- Four relay outputs on GPIO18-21 (`zephyr,user` `relay-gpios`), off at boot; shell
  `relay [<n> on|off|toggle]`; Home Assistant switches via MQTT discovery.
- GPIO22 reserved for an external LED strip.

## [0.2.0] - 2026-12-08

### Added

- Maximum LED brightness in percent: setting `app/max_bri`, shell `led max [1-100]`
  (stored, applied at once). HA keeps the full 0-255 scale.

### Fixed

- SMP uploads over Wi-Fi timed out: Wi-Fi power save off (RTT ~100 ms → ~5 ms) and
  slot 1 erased progressively instead of all at once on the first chunk.

## [0.1.0] - 2026-12-07

### Added

- MCUboot (sysbuild, development key), Wi-Fi auto-connect from stored credentials, DHCP.
- MQTT client with mDNS host resolving and settings-based configuration.
- Home Assistant MQTT discovery: JSON-schema RGB light with brightness and availability.
- WS2812 LED over I2S (nanoESP32-C6 on-board LED, GPIO8).
- UART shell; MCUmgr SMP over UDP with image and OS groups.
