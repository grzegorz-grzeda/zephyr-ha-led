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
M=~/projects/g2labs-zephyr-node-core   # the Node core module, at the commit west.yml pins
west build -p -b esp32c6_devkitc/esp32c6/hpcore --sysbuild apps/zephyr-ha-led -d apps/zephyr-ha-led/build -- -DZEPHYR_EXTRA_MODULES=$M   # pristine production build (app unsigned)
west build -p -b esp32c6_devkitc/esp32c6/hpcore --sysbuild apps/zephyr-ha-led -d apps/zephyr-ha-led/build-dev -- -DZEPHYR_EXTRA_MODULES=$M -DSB_EXTRA_CONF_FILE=sysbuild-dev.conf   # dev/bench build
west build -d apps/zephyr-ha-led/build                                                                      # incremental
west flash -d apps/zephyr-ha-led/build-dev      # bench board only: dev MCUboot + dev-signed app, settings kept (rebuilds first if sources changed)
python3 apps/zephyr-ha-led/scripts/console.py --wait 3 "node diag" "node web"   # shell over USB serial
```

`west flash` of the production build (`build/`) writes the production MCUboot and an unsigned app it refuses: the board has no bootable app until an owner-signed image is written to slot 0. Never do that to iot-06/iot-11 unless the owner asked.

- Tests: `python3 -m unittest discover -s scripts/tests` (signing script, needs the venv's imgtool; CI job `scripts`). `west twister -T tests -p native_sim/native/64` (from the workspace: `-T apps/zephyr-ha-led/tests -x ZEPHYR_EXTRA_MODULES=$M`) runs `tests/unit` (ztest), also in CI; a release needs it green. They run under ASan and UBSan and stop at the first error. Pure logic lives in files with no kernel calls (`progress.c`, `tenths.c`, `policy.c`, `led_fx.c`, and the declarations `fields.c`, `ha.c`, `web_app.c` with fakes in `tests/unit/src/stubs.c`) so the tests build them; put new logic there and add a test with every change. `test_disc.c` and `test_web.c` compare Discovery and the page tabs to `zled_goldens.h` (zled v0.20.1). Wi-Fi, MQTT, HTTP serving and the LED driver still need hardware checks: see `docs/agents/development.md`.
- Lint: none configured; follow Zephyr style (tabs, 100 columns) as in `src/`.
- FOTA without USB: `smpmgr --ip <ip> --timeout 5 --mtu 512 image upload ...` (flaky on weak Wi-Fi), or HA **Install** (HTTP from HA `/local/zled/`).
- Release: bump `VERSION` (a candidate: `EXTRAVERSION = rc.N`, tag `vX.Y.Z-rc.N`, a GitHub pre-release HA does not offer), add the `CHANGELOG.md` section, commit, `git tag vX.Y.Z && git push origin main vX.Y.Z`. CI builds the production and bench variants, makes the SBOM and a draft release; the owner signs and publishes it with `scripts/sign_release.py vX.Y.Z` (`docs/agents/development.md`, Release).

## Architecture

Zephyr app for the MuseLab nanoESP32-C6 (ESP32-C6, 8 MB flash), MCUboot (swap using offset) via sysbuild, on the G2Labs Node core (`g2labs-zephyr-node-core`, pinned in `west.yml`, `list(APPEND SNIPPET node-core)` in `CMakeLists.txt`). The core owns the `app/` settings handler, Wi-Fi and setup mode, the configuration page (access rules, `/`, `/save`, `/alive`, API token), HTTP and SMP FOTA, settings over SMP, the clock, the task watchdog, diagnostics, the BOOT button's factory reset, the MQTT client and the HA base entities; its shell is `node ...`. zled's modules in `src/`, sharing `app.h`:

- `fields.c` zled's settings as Node core Fields (`app/*` → `struct app_config app_cfg`, same keys and stored text as before, all SMP-writable; defaults in `app.h`). A change from the page, shell, MQTT or SMP goes through `node_config_set()` and the Field's `on_change` hook applies it (`led_set_*`, `relay_set_auto`, `climate_set_*` apply only, they store nothing). `state.c` saved light/relay state (`state/*`, debounced).
- `led.c` WS2812 over I2S (data on one pin, `app/led_pin`: GPIO8 board LED by default, GPIO22 strip; moved at runtime through pinctrl, ADR-0006), effects (engine in `led_fx.c`: state in `struct fx`, no globals), HSV fades, gamma, `app/led_count` of up to 300 (`LED_COUNT_MAX` = devicetree `chain-length`). Progress bar math in `progress.c` (unit-tested).
- `light_json.c` the light's JSON, shared by MQTT `set` and the HTTP API; a bad value refuses the whole command.
- `climate.c` optional sensors on I2C0 (GPIO6 SDA, GPIO7 SCL, looked for at boot, SPEC-0002): temperature/humidity from SHT3x 0x44/0x45 or AHT20 0x38, pressure from BMP280 0x76/0x77 (BME280 driver, forced mode); read every `app/th_interval` s, offsets `app/t_offset`/`h_offset` in tenths (not for pressure); HA sensors only when present; readings in the diagnostics (`node_app_diag_extra`), JSON from `climate_json()` in `tenths.c`.
- `relay.c` GPIO outputs (devicetree `relay-gpios`, 4 on the board) with boot policies and auto-off (the Relays cards in `fields.c` name pin and polarity from the same property); `main.c` boot order and the BOOT short press (toggle) / factory-reset (red) hooks.
- `ha.c` HA entities (descriptors; the light as a raw Discovery hook with the full device block; Temperature/Humidity only with a T/RH sensor, Pressure only with a BMP280), command subscriptions and state publishers (`ha_*_changed()` marks them dirty).
- `web_app.c` Identify on the Status tab, `/api/light` (`NODE_API_DEFINE`, bearer token from the Access tab or `node web token new`).
- Planned reboots go through `node_reboot()`: MQTT `offline` first, log flushed. Do not call `sys_reboot` directly for them.
- MCUboot (from 1.0.0) is ECDSA P-256 and trusts only the production key `home-fw-signing-a` (`sysbuild.conf`, `keys/home-fw-signing-a.pub.pem`); the production build leaves the app unsigned (`sysbuild.cmake`) and the owner signs releases (`scripts/sign_release.py`). `sysbuild-dev.conf` is the bench variant with MCUboot's ECDSA dev key: never flash it on iot-06/iot-11. See `docs/agents/development.md`.

More: `docs/README.md` (index), `docs/architecture/overview.md`, `docs/agents/development.md`. User docs: `README.md`.

## Rules for agents

- Never type, read back or store a real password (Wi-Fi, MQTT, admin). The owner enters them (phone setup page, shell). Test saves with empty password fields: they keep the stored values.
- Two physical boards exist: `404cca57c89c` (board LED, iot-06, 10.0.20.45) and `404cca57ca3c` (60-LED strip on GPIO22, iot-11, 10.0.20.49); both store `app/led_pin` 22. Check the MAC (`esptool read-mac`) before an erase.
- Never `esptool erase-flash` a board unless the owner asked: it wipes its configuration and it can only be re-provisioned by the owner.
- A temporary test image with auth bypassed (a patched local Node core checkout) must never be committed; restore the module before `west flash` of a real build (west rebuilds from the current sources).
- Never read, export or touch the production private key, and never run `scripts/sign_release.py` for real: signing and publishing are the owner's. Dev builds are signed with MCUboot's public dev key: never call them production-ready.
- Keep `README.md`, `CHANGELOG.md`, `GLOSSARY.md` and `docs/` in step with every user-visible change. The owner's network docs (`~/projects/home-network`, `docs/services/mosquitto.md`, `docs/nodes/iot-06.md`, `iot-11.md`) list the firmware version per board.
