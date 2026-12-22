---
id: arch/overview
type: architecture
title: Firmware architecture
status: ready
group: firmware
related: [ADR-0001, ADR-0002, ADR-0003, ADR-0004, ADR-0005, agent/development]
created: 2026-12-08
updated: 2026-12-19
source: code at v0.12.1; Node core migration (module ISSUE-0009)
---

# Firmware architecture

One Zephyr application on an ESP32-C6, booted by MCUboot. It drives WS2812 LEDs and four relay outputs, talks to Home Assistant over MQTT and serves a configuration page. All runtime configuration lives in the settings (NVS) partition, so one image fits every board.

## Flash layout (8 MB part, Zephyr's 4 MB default table)

| Offset | Size | Partition |
|---|---|---|
| `0x000000` | 64 KB | MCUboot (USB flashing only) |
| `0x020000` | 1792 KB | image-0: running app |
| `0x1e0000` | 1792 KB | image-1: FOTA download slot |
| `0x3b0000` | 192 KB | storage: settings (NVS): Wi-Fi credentials, `app/*`, `state/*` |

MCUboot swaps using offset, rejects downgrades (ADR-0001) and checks the image signature: ECDSA P-256, only the production key `home-fw-signing-a` (from 1.0.0; the owner signs releases locally, `scripts/sign_release.py`). The bench variant (`sysbuild-dev.conf`) trusts MCUboot's public dev key instead.

## Modules

The Node core ([g2labs-zephyr-node-core](https://github.com/grzegorz-grzeda/g2labs-zephyr-node-core), a Zephyr module pinned in `west.yml`, enabled by its `node-core` snippet) owns the `app/` settings handler, Wi-Fi and setup mode, the configuration page and its access rules, HTTP and SMP FOTA, settings over SMP, the clock, the task watchdog, image confirmation, diagnostics, the BOOT button's factory reset, the MQTT client and the Home Assistant base entities (Firmware, Restart, diagnostic sensors). zled declares its part as tables the core reads:

| File | Role |
|---|---|
| `main.c` | Boot order: `node_init()` (settings load, diagnostics, watchdog) → LED → relays → climate → `node_start()` (clock, button, Wi-Fi or setup mode, page, MQTT); BOOT short press toggles the light, the factory-reset hold turns it red |
| `fields.c` | zled's settings as Node core Fields (`app/*` → `app_cfg`): Light, Relays (one card per devicetree relay), Sensor tabs; defaults in `app.h`; `on_change` hooks apply a change at once |
| `ha.c` | Home Assistant: entity descriptors, the light's raw Discovery hook (full device block), climate sensors when present, command subscriptions, state publishers |
| `web_app.c` | Identify on the Status tab, HTTP API `/api/light` (`NODE_API_DEFINE`, bearer token) |
| `state.c` | Saved light and relay state, written 3 s after the last change |
| `led.c` | WS2812 over I2S, 22 effects (Progress bar included) on a speed-scaled clock, HSV fades, gamma, output cap, LED count (ADR-0005) |
| `climate.c` | Optional SHT3x or AHT20 (temperature, humidity) and BMP280 (pressure) on I2C0, found at boot: periodic single-shot reads, offsets, `climate` shell, readings in the diagnostics (SPEC-0002) |
| `progress.c` | Progress bar math and parsing, no Zephyr dependencies (host-testable) |
| `tenths.c` | Tenths as text (`-1.5`), climate readings and offsets, the `climate` JSON; unit-tested |
| `policy.c` | Boot policies (off/on/last) of the light and relays; unit-tested |
| `led_fx.c` | Effect engine of `led.c`: pixels from `struct fx`, output math (gamma, cap), color fades; unit-tested |
| `light_json.c` | The light's JSON: commands (MQTT `set`, HTTP API) and state |
| `relay.c` | Relay outputs, boot policies, auto-off timers |

## Threads and timing

- System work queue: LED rendering (30 ms tick; a 300-LED frame blocks it for about 10 ms), relay timers, state saving, button work, climate reads (SHT3x about 16 ms, AHT20 about 80 ms, BMP280 forced about 40 ms). Fed to the task watchdog every second (10 s deadline).
- Clock thread (Node core): waits for an address, syncs (2 s per server address), sleeps an hour or until `node clock sync`.
- Node core: MQTT thread (watchdog 300 s; zled's subscriptions, Discovery hooks and publishers run there), FOTA thread (60 s), HTTP server thread (page, `/api/light`, Field `on_change` hooks of a page save), captive DNS thread (setup mode only), shell.

## Interfaces (the SemVer contract)

- Settings keys: `app/host`, `port`, `user`, `pass`, `prefix`, `discovery`, `max_bri`, `fade_ms`, `led_count`, `led_pin`, `api_token`, `fx_speed`, `fx_reverse`, `th_interval`, `t_offset`, `h_offset`, `led_boot`, `relay<n>_boot`, `relay<n>_auto`, `fw_url`, `ntp`, `tz`, `admin`; `state/*`; Wi-Fi credentials.
- MQTT topics under `<prefix>/<device id>/` and discovery under `<discovery>/…/zled_<device id>…`; table in `README.md`.
- Configuration page form field names (scripted clients use them).

## Security model

| Asset | Protection today | Gap |
|---|---|---|
| Firmware integrity | MCUboot signature check (production key `home-fw-signing-a`, ECDSA P-256), downgrade prevention | MCUboot itself not verified by ROM (ISSUE-0004); unauthenticated SMP upload (ISSUE-0005) |
| Stored secrets | none (plain NVS) | flash encryption, secure boot (ISSUE-0004) |
| Configuration page | HTTP Basic + login pause; CSRF token + Origin check; no framing; open to setup-AP clients only until an admin password is set | plain HTTP on the LAN (ISSUE-0003) |
| MQTT | username/password | plain TCP, shared account per firmware (ISSUE-0003) |
| SMP (UDP 1337) | none | anyone on the LAN can upload an image (still signature-checked) |
| Setup AP | open, 15 min, only without stored Wi-Fi | anyone nearby can configure a fresh device |
