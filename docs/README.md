---
id: docs/index
type: topic
title: Documentation index
status: ready
created: 2026-12-08
updated: 2026-12-22
---

# Documentation index

Start with [CLAUDE.md](../CLAUDE.md) (project profile, rules), then [agents/development.md](agents/development.md).

## Topics

### product

| id | title | status | one line |
|---|---|---|---|
| [topic/product](topics/product.md) | Product: what zephyr-ha-led is and for whom | ready | Scope, users, what it is not |
| [topic/history](topics/history.md) | Project history | ready | How the firmware got here, release by release |

## Agent guides

### workflow

| id | title | status | one line |
|---|---|---|---|
| [agent/development](agents/development.md) | Build, flash, test and release on real boards | ready | Commands, boards, hardware test procedures, gotchas, release |

## Architecture

### firmware

| id | title | status | one line |
|---|---|---|---|
| [arch/overview](architecture/overview.md) | Firmware architecture | ready | Flash layout, modules, threads, interfaces, security model |
| [ADR-0001](architecture/adr/0001-mcuboot-swap-offset-no-downgrade.md) | MCUboot with swap using offset and downgrade prevention | done | Bootloader, slots, rollback |
| [ADR-0002](architecture/adr/0002-http-fota-from-home-assistant.md) | Firmware updates over HTTP from Home Assistant | done | HA update entity drives FOTA |
| [ADR-0003](architecture/adr/0003-setup-ap-and-configuration-page-access.md) | Setup access point and who may use the configuration page | done | Open AP with time limit, admin password |
| [ADR-0004](architecture/adr/0004-confirm-image-after-broker.md) | Confirm a new image only after it reaches the MQTT broker | done | Rollback when the new image cannot connect |
| [ADR-0005](architecture/adr/0005-one-image-runtime-led-count.md) | One image for every board: mirrored LED pins and a runtime LED count | superseded | GPIO8+GPIO22, `app/led_count` |
| [ADR-0006](architecture/adr/0006-runtime-led-data-pin.md) | LED data on one pin chosen at runtime | done | `app/led_pin`, pinctrl at runtime |

## Specs

### security

| id | title | status | one line |
|---|---|---|---|
| [SPEC-0001](specs/0001-production-readiness-baseline.md) | Production readiness baseline | ready | What must hold before the device is sold (CRA) |
| &nbsp;&nbsp;[ISSUE-0001](issues/0001-own-signing-key.md) | Sign images with an own key (owner-signed, ADR-0009) | in-progress | Production key `home-fw-signing-a` in MCUboot (1.0.0); boards still to move over USB |
| &nbsp;&nbsp;[ISSUE-0002](issues/done-0002-unit-tests-in-ci.md) | Unit tests on native_sim, run by twister in CI | done | ztest on native_sim in CI: TZ, form, FOTA header, LED effects, parsing |
| &nbsp;&nbsp;[ISSUE-0003](issues/0003-tls-and-device-identity.md) | TLS for MQTT and the configuration page, per-device MQTT identity | ready | No plaintext secrets on the LAN |
| &nbsp;&nbsp;[ISSUE-0004](issues/0004-secure-boot-flash-encryption.md) | Secure boot and flash encryption on a spare board | ready | Needs ISSUE-0001 |
| &nbsp;&nbsp;[ISSUE-0005](issues/0005-authenticated-image-upload.md) | No unauthenticated image upload over SMP | ready | Close mcumgr upload path |
| &nbsp;&nbsp;[ISSUE-0006](issues/0006-build-provenance.md) | Build provenance checked before the owner signs | ready | Attested CI assets, `gh attestation verify` before the key export |

### sensors

| id | title | status | one line |
|---|---|---|---|
| [SPEC-0002](specs/0002-aht20-bmp280-climate.md) | AHT20 + BMP280 climate module | in-progress | AHT20 for T/RH, BMP280 for pressure, same image |
| &nbsp;&nbsp;[ISSUE-0007](issues/0007-aht20-bmp280-climate.md) | Read an AHT20 and a BMP280, publish pressure | in-progress | Drivers, climate JSON, HA Pressure entity |
