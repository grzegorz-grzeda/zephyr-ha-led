---
id: ISSUE-0001
type: issue
title: Sign images with an own key (owner-signed, ADR-0009)
status: in-progress
spec: SPEC-0001
group: security
related: [ADR-0001, ADR-0002, ISSUE-0006]
created: 2026-12-08
updated: 2026-12-21
---

# ISSUE-0001: Sign images with an own key (owner-signed, ADR-0009)

Replace MCUboot's public development key with an own key, as part of SPEC-0001. Decided in the
owner's home-network repo: ADR-0007 (firmware signing keys) and ADR-0009 (one ECDSA P-256 key
`home-fw-signing-a` for all home MCUboot firmware, kept only in the password vault). That
replaced this issue's first plan, a key held by CI in a GitHub secret: CI never holds the
private key, the owner signs each release locally. Release 1.0.0.

## Acceptance criteria

- [x] MCUboot embeds only `home-fw-signing-a` (CI-checked: `scripts/check_mcuboot_key.py` on the production build, plus the `.config` key file).
- [x] CI never holds the private key; the owner signs with `scripts/sign_release.py` (draft release, owner-signed image, then publish).
- [x] Key handling is in home-network ADR-0009 and `SECURITY.md` (rotation or leak: a new key `home-fw-signing-b` and a USB reflash of MCUboot on every Node).
- [x] On one board after the USB move, FOTA of the dev-signed image is refused, and the owner-signed image boots and confirms. (2026-12-22, iot-06: a dev-signed 1.0.0+1 over SMP marked for test was refused by MCUboot, slot 1 erased; the owner-signed 1.0.0 over HTTP FOTA swapped, booted and confirmed after MQTT.)
- [x] iot-06 and iot-11 moved over USB to `mcuboot-v1.0.0.bin` plus the owner-signed 1.0.0. (2026-12-22; both online, image confirmed.)

## Test plan

Flash `mcuboot-v1.0.0.bin` and the owner-signed app on one board (README, "From 0.x to 1.x");
FOTA `zephyr-ha-led-v1.0.0.dev-signed.bin`: MCUboot refuses it and the running image stays;
FOTA the owner-signed image (a re-install passes downgrade prevention): boots and confirms
after reaching the broker.

## Notes for the agent

`SB_CONFIG_BOOT_SIGNATURE_KEY_FILE` in `sysbuild.conf` is the public half
(`keys/home-fw-signing-a.pub.pem`); `sysbuild.cmake` builds the app unsigned. The private key
is the owner's: never read, export or use it, never run `scripts/sign_release.py` for real.
USB flashing of the owner's boards needs the owner's go.

## Out of scope

Hardware secure boot (ISSUE-0004). Build provenance (ISSUE-0006).
