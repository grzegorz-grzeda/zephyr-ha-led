# CLAUDE.md

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

## Project profile
- Type: iot
- Git: main-direct; default branch `main`
- Commit target: main
- SemVer contract: breaking (MAJOR) = a change that makes a device lose or misread its stored configuration (settings keys and value formats under `app/`, `state/`, Wi-Fi credentials), renames MQTT topics or Home Assistant entity `unique_id`s, changes the flash partition layout or the MCUboot mode, or needs a bootloader re-flash over USB. New settings, topics, entities, shell commands, page fields = MINOR. Fixes = PATCH.
- Commercial: internal (public showcase on GitHub, Apache-2.0); not sold
- Compliance: GDPR no (no personal data; Wi-Fi/MQTT secrets only). CRA: not placed on the EU market today; the gap list is SPEC-0001
- Docs language: English (talk to the owner in Polish)

## Commands

Workspace: `~/zephyrproject` (west T2, this app at `apps/zephyr-ha-led`). Every command from `~/zephyrproject`:

```bash
source .venv/bin/activate
export ZEPHYR_SDK_INSTALL_DIR=~/zephyr-sdk-1.0.1
west build -p -b esp32c6_devkitc/esp32c6/hpcore --sysbuild apps/zephyr-ha-led -d apps/zephyr-ha-led/build   # pristine build
west build -d apps/zephyr-ha-led/build                                                                      # incremental
west flash -d apps/zephyr-ha-led/build          # USB: MCUboot + app, settings kept (rebuilds first if sources changed)
python3 apps/zephyr-ha-led/scripts/console.py --wait 3 "diag" "web"   # shell over USB serial
```

- Tests: `west twister -T tests -p native_sim/native/64` (from the workspace: `-T apps/zephyr-ha-led/tests`) runs `tests/unit` (ztest), also in CI; a release needs it green. They run under ASan and UBSan and stop at the first error. Pure logic lives in files with no kernel calls (`tz.c`, `progress.c`, `tenths.c`, `policy.c`, `form.c`, `fota_image.c`, `led_fx.c`) so the tests build them; put new logic there and add a test with every change. `tests/unit/src/tz_vectors.h` is generated from glibc by `tests/unit/tools/tz_vectors.c` (CI checks it). Wi-Fi, MQTT, HTTP serving and the LED driver still need hardware checks: see `docs/agents/development.md`.
- Lint: none configured; follow Zephyr style (tabs, 100 columns) as in `src/`.
- FOTA without USB: `smpmgr --ip <ip> --timeout 5 --mtu 512 image upload ...` (flaky on weak Wi-Fi), or HA **Install** (HTTP from HA `/local/zled/`).
- Release: bump `VERSION`, add the `CHANGELOG.md` section, commit, `git tag vX.Y.Z && git push origin main vX.Y.Z`. CI builds, makes the SBOM and publishes the GitHub release.

## Architecture

Zephyr app for the MuseLab nanoESP32-C6 (ESP32-C6, 8 MB flash), MCUboot (swap using offset) via sysbuild. One module per concern in `src/`, all sharing `app.h`:

- `config.c` settings `app/*` → `struct app_config app_cfg` (strings in NVS, no NUL); `state.c` saved light/relay state (`state/*`, debounced).
- `led.c` WS2812 over I2S (data on one pin, `app/led_pin`: GPIO8 board LED by default, GPIO22 strip; moved at runtime through pinctrl, ADR-0006), effects (engine in `led_fx.c`: state in `struct fx`, no globals), HSV fades, gamma, `app/led_count` of up to 300 (`LED_COUNT_MAX` = devicetree `chain-length`). Progress bar math in `progress.c` (unit-tested).
- `light_json.c` the light's JSON, shared by MQTT `set` and the HTTP API; a bad value refuses the whole command.
- `climate.c` optional SHT3x on I2C0 (GPIO6 SDA, GPIO7 SCL, 0x44 or 0x45, looked for at boot): read every `app/th_interval` s, offsets `app/t_offset`/`h_offset` in tenths; HA sensors only when present.
- `clock.c` SNTP thread (DHCP option 42 server, then `app/ntp`, IPv4 only, every resolved address), hourly; `app/tz` POSIX TZ parsed by `tz.c` (unit-tested against glibc vectors). Log timestamps are realtime UTC.
- `relay.c` 4 GPIO outputs with boot policies and auto-off; `button.c` BOOT (GPIO9): toggle / 10 s factory reset.
- `wifi.c` auto-connect from stored credentials; with none, `provision.c` opens the open setup AP + DHCP + catch-all DNS.
- `web.c` configuration page (Zephyr HTTP server, port 80): open to setup-AP clients, HTTP Basic `admin` otherwise; CSRF token + Origin check, login pause. `/api/light` HTTP API with a bearer token (`app/api_token`, made on the Access tab or `web token new`). Header values need `CONFIG_HTTP_SERVER_MAX_HEADER_LEN` (128); longer ones are dropped silently.
- `mqtt_ha.c` MQTT 3.1.1 + Home Assistant discovery (light, switches, numbers, sensors, update, button); confirms a new image after the first broker connection (`health.c`).
- `smp_hooks.c` SMP `os reset` tells HA first (offline); SMP settings group behind an access hook: write only, allow-listed non-secret `app/` keys, stored at once (`scripts/smp_setting.py`). Never add the SMP shell group: SMP is unauthenticated.
- Planned reboots go through `app_reboot()` (`health.c`): MQTT `offline` first, log flushed. Do not call `sys_reboot` directly for them.
- `fota.c` HTTP download into slot 1, header version check; `health.c` task watchdog; `diag.c` reset cause and link data.

More: `docs/README.md` (index), `docs/architecture/overview.md`, `docs/agents/development.md`. User docs: `README.md`.

## Rules for agents

- Never type, read back or store a real password (Wi-Fi, MQTT, admin). The owner enters them (phone setup page, shell). Test saves with empty password fields: they keep the stored values.
- Two physical boards exist: `404cca57c89c` (board LED, iot-06, 10.0.20.45) and `404cca57ca3c` (60-LED strip on GPIO22, iot-11, 10.0.20.49); both store `app/led_pin` 22. Check the MAC (`esptool read-mac`) before an erase.
- Never `esptool erase-flash` a board unless the owner asked: it wipes its configuration and it can only be re-provisioned by the owner.
- A temporary test image with auth bypassed must never be committed; restore `src/web.c` before `west flash` of a real build (west rebuilds from the current sources).
- Images are signed with MCUboot's public development key (ISSUE-0001): never call a build production-ready.
- Keep `README.md`, `CHANGELOG.md`, `GLOSSARY.md` and `docs/` in step with every user-visible change. The owner's network docs (`~/projects/home-network`, `docs/services/mosquitto.md`, `docs/nodes/iot-06.md`, `iot-11.md`) list the firmware version per board.
