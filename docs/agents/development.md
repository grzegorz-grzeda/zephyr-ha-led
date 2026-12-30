---
id: agent/development
type: agent
title: Build, flash, test and release on real boards
status: ready
group: workflow
related: [arch/overview, topic/history, SPEC-0001]
created: 2026-12-08
updated: 2026-12-22
source: v0.1.0-v0.12.1 development sessions; Node core migration (module ISSUE-0009)
---

# Build, flash, test and release on real boards

How to work on this firmware without breaking the owner's two boards: the commands, how each feature was verified on hardware, and the traps already hit. Unit tests (`tests/unit`, `west twister -T tests -p native_sim/native/64`, ASan and UBSan on) cover the pure logic (progress, parsing, boot policies, LED effects and output) and zled's declarations on the Node core: Fields (keys, defaults, limits, SMP flags), Home Assistant Discovery against zled's goldens and the Light, Relays and Sensor tabs byte for byte. TZ, form, CSRF/Origin and FOTA header tests live in the Node core module. Wi-Fi, MQTT, HTTP serving and the LED driver still need the hardware checks below.

## Environment

- West T2 workspace `~/zephyrproject`, venv `~/zephyrproject/.venv`, SDK `~/zephyr-sdk-1.0.1` (`ZEPHYR_SDK_INSTALL_DIR`).
- Zephyr and the Node core (`g2labs-zephyr-node-core`) are pinned in `west.yml` (also what CI uses). `name-allowlist` must keep `tf-psa-crypto`: mbedtls fails without it.
- The local workspace's manifest is Zephyr's, so it does not know the Node core: pass `-DZEPHYR_EXTRA_MODULES=$M` to `west build` (sysbuild forwards it) and `-x ZEPHYR_EXTRA_MODULES=$M` to `west twister`, with `M=~/projects/g2labs-zephyr-node-core` checked out at the commit `west.yml` pins.
- `west blobs fetch hal_espressif` once per workspace (Wi-Fi blobs).
- Tools in the venv: `esptool`, `smpmgr`, `imgtool`, `pyserial`.

## Commands

```bash
cd ~/zephyrproject && source .venv/bin/activate && export ZEPHYR_SDK_INSTALL_DIR=~/zephyr-sdk-1.0.1
M=~/projects/g2labs-zephyr-node-core
west build -p -b esp32c6_devkitc/esp32c6/hpcore --sysbuild apps/zephyr-ha-led -d apps/zephyr-ha-led/build -- -DZEPHYR_EXTRA_MODULES=$M                                        # production build
west build -p -b esp32c6_devkitc/esp32c6/hpcore --sysbuild apps/zephyr-ha-led -d apps/zephyr-ha-led/build-dev -- -DZEPHYR_EXTRA_MODULES=$M -DSB_EXTRA_CONF_FILE=sysbuild-dev.conf  # dev/bench build
west twister -T apps/zephyr-ha-led/tests -p native_sim/native/64 --enable-ubsan -x ZEPHYR_EXTRA_MODULES=$M
python3 -m unittest discover -s apps/zephyr-ha-led/scripts/tests -v   # sign_release.py, mcuboot_image.py
west flash -d apps/zephyr-ha-led/build-dev    # bench boards only
esptool --port /dev/ttyACM0 read-mac          # which board is on USB
python3 apps/zephyr-ha-led/scripts/console.py --reset --wait 30 "node diag" "node web" "led count"
```

`west flash` rebuilds first when sources changed: it flashes what the sources say *now*, not the last build (bit us once with a temporary test image). The esp32 runner has no `--skip-rebuild`.

Two variants (1.0.0 on):

- **Production build** (`sysbuild.conf`, the default): MCUboot trusts only the production key `home-fw-signing-a` (`keys/home-fw-signing-a.pub.pem`). Sysbuild would sign the app with the first `SB_CONFIG_BOOT_SIGNATURE_KEY_FILE` entry, which is public-only here, so `sysbuild.cmake` sees that and adds `sysbuild/unsigned_app.cmake` to the app's image configuration scripts (after sysbuild's own `MAIN_image_default.cmake`, so it wins in `.config.sysbuild`): `CONFIG_MCUBOOT_SIGNATURE_KEY_FILE=""`, `CONFIG_MCUBOOT_GENERATE_UNSIGNED_IMAGE=y`. `zephyr.signed.bin` then carries a SHA-256 TLV and no signature: it does not boot on a production MCUboot until the owner signs `zephyr.bin`. `west flash` of the production build therefore writes the production MCUboot and an app it refuses: the board has no bootable app until an owner-signed image is written to slot 0 (`esptool ... 0x20000 zephyr-ha-led-vX.Y.Z.signed.bin`). `CMakeLists.txt` writes the build's own `imgtool sign` arguments (from the post-build command `cmake/mcuboot.cmake` set up, `--key` dropped) to `zephyr/zephyr.imgtool-args`. The Node core warns "MCUboot signature type NONE" for this build: it reads `GENERATE_UNSIGNED_IMAGE` as no signature, but MCUboot is ECDSA here.
- **Bench variant** (`-DSB_EXTRA_CONF_FILE=sysbuild-dev.conf`): MCUboot and the app use MCUboot's ECDSA dev key `root-ec-p256.pem`; the Node core compiles `"devkey":true` into the diagnostics, so this app's payload differs from the production build's. Release assets therefore sign the **production** payload with the dev key (`zephyr-ha-led-vX.Y.Z.dev-signed.bin`): a bench board runs exactly the bytes production Nodes get (and shows no `devkey`).

Never `west flash` a dev build on `iot-06`/`iot-11`: it replaces their MCUboot with one that boots anything signed with the public dev key. The owner's Nodes get the release's `mcuboot-vX.Y.Z.bin` and owner-signed image (README, "From 0.x to 1.x").

## Boards

| Device ID | MAC | Home network | Hardware |
|---|---|---|---|
| `404cca57c89c` | `40:4C:CA:57:C8:9C` | iot-06, `10.0.20.45` | board LED only (`led count 1`) |
| `404cca57ca3c` | `40:4C:CA:57:CA:3C` | iot-11, `10.0.20.49` | 60-LED WS2812B strip on pin 22, fed from USB 5 V, output capped at 20 % |

Both have the owner's Wi-Fi, MQTT and admin passwords stored. Erasing flash wipes them and only the owner can re-provision (phone, setup AP). Flashing over USB or FOTA keeps the `storage` partition.

## Verifying on hardware

- **Boot and broker**: console log shows `zephyr-ha-led <version>`, `connected` (Wi-Fi), `connected to <broker>:<port>` (MQTT), both from the Node core. A new FOTA image is only confirmed after that; otherwise MCUboot reverts after the 5 min confirm timeout.
- **Configuration page from the LAN**: `curl -s -o /dev/null -w '%{http_code}' http://<ip>/` must be `401` (password set) or `403` (no admin password yet).
- **Page content and saving without the owner's password**: build a throw-away image whose `check_access()` (the Node core's `src/node_web.c`, in a local checkout passed as `ZEPHYR_EXTRA_MODULES`) lets every client in, flash it *with the patch in place*, test, then restore the module and flash the real build. Never commit the patch. With it:
  - fetch the page, the Node core's `scripts/web_form.py page.html > body.txt` (passwords empty = kept);
  - attack cases must be 403: no `csrf` field, wrong token, `Origin: http://evil.example`, a foreign `Referer`, a look-alike origin, a token from before a reboot;
  - a good POST (`Origin: http://<ip>`) gives 200 "Saved", the device reboots and reconnects to Wi-Fi and MQTT (proves the secrets were kept).
- **Setup mode**: `node web setup` on the shell opens the AP without erasing anything (reboots after 15 min). The PC has no Wi-Fi: the phone flow is the owner's test.
- **Climate**: without a sensor `climate` prints `no climate sensor` and HA gets no climate entities (without an AHT20 its driver logs "Failed to initialize status register." at boot: expected). With the AHT20 + BMP280 module (GPIO6/7, 3V3, restart after connecting) the log shows `AHT20 at aht20@38` and `BMP280 at bme280@7x`, `climate` prints both lines, `zled/<id>/climate` carries temperature, humidity and pressure every `app/th_interval` s and HA gets Pressure (SPEC-0002).
- **Clock**: about 15 s after boot the log shows `<local time> from <server>`; `node clock` prints the time and the last sync, `node diag` has `"time"` and `"synced"`. `node clock tz bogus` must be refused. The TZ code and its glibc vectors are the Node core's.
- **Settings over SMP**: the Node core's `scripts/smp_setting.py <ip> fade_ms <current value>` stores and applies at once (`node config get fade_ms`); `pass`, `api_token`, `led_pin 5`, `tz bogus` must give `EACCESSDENIED`. A long value: `smp_setting.py <ip> fw_url <current url>` (the URL from `node config get fw_url`, up to 127 characters) must store; `node config get fw_url` on the console then shows it unchanged (SMP reads are refused; SMP value length 128, as zled). Write only values the board already has, unless the owner asked for a change.
- **Offline before restart**: with the serial console open, `smpmgr --ip <ip> os reset` must log `restart: requested over SMP`, then `told the broker: offline`, then the reboot.
- **Restart watch**: `curl http://<ip>/alive` changes after every boot. The saved page's script: serve a copy with a fake `/alive` (old ID, then a new one; or the old one forever) and check it returns to `/`, and shows the 30 s and 90 s notes (thresholds shortened in the copy).
- **Token buttons**: on the throw-away auth-bypass image, `curl -d "csrf=<csrf from />&act=token_new" http://<ip>/save` must show a 32-hex token and `/api/light` then answers 401 (on); `act=token_off` shows "The HTTP API is off" and 403 after. The shell's `node web token new` does not cover the page's path.
- **Progress and HTTP API**: `led progress 30` and `led fx` (Progress marked). **First ask the owner**: a token may already be theirs (`zled-test.sh` uses one), and `node web token new` replaces it. With their OK make a throw-away token with `node web token new`, then `curl` `/api/light`: 401 without it, `GET` gives the state, `POST {"progress":12.5}` 200, `{"progress":120}`/unknown effect/garbage 400 and nothing changes. Finish with `node web token off` (403 after) so the owner makes their own. `progress.c` changes: `tests/unit/src/test_progress.c`.
- **Watchdog**: `node diag hang` blocks the system work queue; expect a reboot after about 10 s and reset cause `watchdog: sysworkq`.
- **Downgrade prevention**: HTTP FOTA of an older image is refused before writing; an older image marked for test over SMP is erased by MCUboot.
- **mDNS**: a query from an ephemeral port gets TTL 10 s by design (RFC 6762 legacy unicast); the configured TTL (`CONFIG_MDNS_RESPONDER_TTL`, 120) applies to real mDNS queriers.

- **Flash, Identify, power-on, cap**: `led flash`, `led flash long`, `led flash bogus` (refused); over the API `{"flash":"short"}` 200 with the state unchanged, `{"flash":"blink"}` 400. `led boot on`/`last` and `led max 50`/`100` must reach HA's Power-on behavior and Maximum output at once; HA's Identify blinks white 2 s. The page's Identify (auth-bypass image): `curl -H "Origin: http://<ip>" -d "csrf=<csrf>&act=identify" http://<ip>/save` gives 204, a bad CSRF or another Origin 403. Put the owner's values back.

## Gotchas

- SMP upload over UDP fails on weak Wi-Fi (RSSI below about -80 dBm): use USB, or HTTP FOTA from HA (TCP).
- The serial port is often held by the owner's `screen`; `fuser /dev/ttyACM0` shows it. Ask before killing it.
- The HTTP server delivers captured headers only in the first callback of a request; anything needed later (auth, origin) must be stored then.
- `ws2812-i2s` always sends `chain-length` pixels: the app fills all 300 and blacks out those past `app/led_count`.
- GPIO9 is the BOOT button and a strapping pin: never put a strip on it.
- Settings values are stored as strings without a NUL (like `settings write string`).
- `west spdx` needs `CONFIG_BUILD_OUTPUT_META=y`; no `--init` any more.
- **SMP upload times out** (`Timeout (2.0s)`, "Connection to device lost") when slot 1 must be erased first (after an update it holds the previous image): add `--timeout 15`. Check `image state-read` either way; the image may be there despite exit code 1.

## Release

1. Bump `VERSION` (SemVer contract in `CLAUDE.md`), add the `CHANGELOG.md` section. A release candidate sets `EXTRAVERSION = rc.N` (tag `vX.Y.Z-rc.N`, changelog section `[X.Y.Z-rc.N]`): CI makes the draft a GitHub pre-release, which Home Assistant's `releases/latest` skips, so it goes to a Node over SMP or USB. Its MCUboot version is `X.Y.Z+0` like the final release's (MCUboot has no pre-release field), so the final installs over it; the Node reports `X.Y.Z-rc.N`.
2. Build and verify on a bench board (dev build).
3. Commit to `main`, `git tag vX.Y.Z`, push both. CI checks the tag against `VERSION`, builds the production and bench variants, checks the dev-signed image has the production payload, makes the SBOM and creates a **draft** release (notes from the changelog): `zephyr-ha-led-vX.Y.Z.bin`, `.imgtool-args`, `.dev-signed.bin`, `mcuboot-vX.Y.Z.bin`, `mcuboot-dev-vX.Y.Z.bin`, SBOM, `SHA256SUMS`. No `.signed.bin`: that name is the owner-signed image Home Assistant downloads, and HA's `releases/latest` skips drafts.
4. The owner signs and publishes, from the repo checkout with the venv active: `scripts/sign_release.py vX.Y.Z --dry-run` first if in doubt, then `scripts/sign_release.py vX.Y.Z`. It downloads the draft (`gh`), checks `SHA256SUMS`, runs `keepassxc-cli attachment-export --stdout <db> <entry> <attachment>` (the Flatpak's CLI; keepassxc-cli asks for the master password on the terminal, the script never sees it) into a 0600 file under `/dev/shm`, checks its public half against `keys/home-fw-signing-a.pub.pem`, signs with the published args, verifies, compares header and payload with the dev-signed image, wipes the key file (also on errors and Ctrl-C), uploads `zephyr-ha-led-vX.Y.Z.signed.bin` and the new `SHA256SUMS`, notes the key name and fingerprint in the release notes and publishes after `y`. Defaults: `~/Passwords.kdbx`, entry `home-fw-signing-a`, attachment `home-fw-signing-a.pem`; override with `--db`/`--entry`/`--attachment` or `ZLED_SIGN_DB`/`ZLED_SIGN_ENTRY`/`ZLED_SIGN_ATTACHMENT`. Agents never run it: the key is the owner's. For 1.0.0 answer N, move iot-06 and iot-11 over USB with the draft's files, then publish (README, "From 0.x to 1.x").
5. Update the owner's network docs (`~/projects/home-network`): the version per board in `docs/services/mosquitto.md`, rebuild its site.
