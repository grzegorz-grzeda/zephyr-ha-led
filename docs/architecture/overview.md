---
id: arch/overview
type: architecture
title: Firmware architecture
status: ready
group: firmware
related: [ADR-0001, ADR-0002, ADR-0003, ADR-0004, ADR-0005, agent/development]
created: 2026-12-08
updated: 2026-12-08
source: code at v0.12.1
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

MCUboot swaps using offset, rejects downgrades (ADR-0001) and checks the image signature (development key, ISSUE-0001).

## Modules

| File | Role |
|---|---|
| `main.c` | Boot order: config → settings load → diag → health → LED → relays → climate → clock → button → Wi-Fi → web → MQTT |
| `config.c` | `app/*` settings → `app_cfg`; defaults from `Kconfig` |
| `state.c` | Saved light and relay state, written 3 s after the last change |
| `led.c` | WS2812 over I2S, 22 effects (Progress bar included) on a speed-scaled clock, HSV fades, gamma, output cap, LED count (ADR-0005) |
| `climate.c` | Optional SHT3x on I2C0: periodic single-shot reads, offsets, `climate` shell |
| `clock.c` | SNTP thread (DHCP's server, then `app/ntp`), local time from `app/tz`, `clock` shell |
| `tz.c` | POSIX TZ parser and civil-time math, no Zephyr dependencies (host-testable) |
| `progress.c` | Progress bar math and parsing, no Zephyr dependencies (host-testable) |
| `tenths.c` | Tenths as text (`-1.5`), climate readings and offsets; unit-tested |
| `policy.c` | Boot policies (off/on/last) of the light and relays; unit-tested |
| `led_fx.c` | Effect engine of `led.c`: pixels from `struct fx`, output math (gamma, cap), color fades; unit-tested |
| `form.c` | Form body parsing, number check, CSRF and Origin checks of the page; unit-tested |
| `fota_image.c` | Image URL split and MCUboot header check (no downgrades) before FOTA writes; unit-tested |
| `light_json.c` | The light's JSON: commands (MQTT `set`, HTTP API) and state |
| `relay.c` | Relay outputs, boot policies, auto-off timers |
| `button.c` | BOOT button: toggle, 10 s factory reset (erase storage) |
| `wifi.c` | Connect to the stored network, retry; start setup mode when none |
| `provision.c` | Setup mode: open AP `zled-<id>`, DHCP server, catch-all DNS, 15 min limit (ADR-0003) |
| `web.c` | Configuration page and its access rules (ADR-0003), HTTP API `/api/light` (bearer token), `/alive` boot ID |
| `smp_hooks.c` | SMP hooks: `os reset` says offline first; settings writes of non-secret `app/` keys only |
| `mqtt_ha.c` | MQTT client thread, HA discovery and commands, diagnostics, update entity |
| `fota.c` | HTTP download into image-1, version check, test boot (ADR-0002) |
| `health.c` | Task watchdog, deferred image confirmation (ADR-0004) |
| `diag.c` | Reset cause, link data, `diag` shell |

## Threads and timing

- System work queue: LED rendering (30 ms tick; a 300-LED frame blocks it for about 10 ms), relay timers, state saving, button work, SHT3x reads (about 16 ms each). Fed to the task watchdog every second (10 s deadline).
- Clock thread: waits for an address, syncs (2 s per server address), sleeps an hour or until `clock sync`.
- MQTT thread (watchdog 300 s), FOTA thread (60 s), HTTP server thread, captive DNS thread (setup mode only), shell.

## Interfaces (the SemVer contract)

- Settings keys: `app/host`, `port`, `user`, `pass`, `prefix`, `discovery`, `max_bri`, `fade_ms`, `led_count`, `led_pin`, `api_token`, `fx_speed`, `fx_reverse`, `th_interval`, `t_offset`, `h_offset`, `led_boot`, `relay<n>_boot`, `relay<n>_auto`, `fw_url`, `ntp`, `tz`, `admin`; `state/*`; Wi-Fi credentials.
- MQTT topics under `<prefix>/<device id>/` and discovery under `<discovery>/…/zled_<device id>…`; table in `README.md`.
- Configuration page form field names (scripted clients use them).

## Security model

| Asset | Protection today | Gap |
|---|---|---|
| Firmware integrity | MCUboot signature check, downgrade prevention | public development key (ISSUE-0001) |
| Stored secrets | none (plain NVS) | flash encryption, secure boot (ISSUE-0004) |
| Configuration page | HTTP Basic + login pause; CSRF token + Origin check; no framing; open only to setup-AP clients | plain HTTP on the LAN (ISSUE-0003) |
| MQTT | username/password | plain TCP, shared account per firmware (ISSUE-0003) |
| SMP (UDP 1337) | none | anyone on the LAN can upload an image (still signature-checked) |
| Setup AP | open, 15 min, only without stored Wi-Fi | anyone nearby can configure a fresh device |
