---
id: topic/history
type: topic
title: Project history
status: ready
group: product
related: [agent/development]
created: 2026-12-08
updated: 2026-12-08
source: git log v0.1.0..v0.12.1
---

# Project history

Built in two days (2026-12-07 and 08) in short verified steps, each released as a tag. Every feature was checked on a real board before it was committed.

| Version | What came in |
|---|---|
| 0.1.0 | RGB LED in HA over MQTT, Wi-Fi from settings, SMP FOTA |
| 0.2.0-0.5.0 | brightness cap, four relays, effects and transitions, HSV fades and gamma |
| 0.6.0 | HA diagnostic sensors, saved state and boot policies |
| 0.7.0 | BOOT button, relay auto-off, task watchdog, HA update entity and Restart |
| 0.8.0 | FOTA from Home Assistant over HTTP (ADR-0002) |
| 0.9.0 | MCUboot downgrade prevention, CI/CD with SBOM and releases (ADR-0001) |
| 0.10.0-0.11.1 | setup AP, configuration page, tabs, CSRF protection (ADR-0003) |
| 0.12.0-0.12.1 | strip on GPIO22 with a runtime LED count (ADR-0005), mDNS TTL 120 s |
| 0.13.0 | 14 new effects, effect speed and direction |
| 0.14.0 | optional SHT3x temperature and humidity sensor |
| 0.15.0 | SNTP wall clock with POSIX time zones |
| 0.16.0 | Progress effect, HTTP API with a token, page layout |
| 0.17.0 | LED data on one pin chosen at runtime (ADR-0006) |
| 0.18.0 | settings over SMP (write only, no secrets), restart watch on the saved page |
| 0.19.0 | offline to HA before planned restarts, tab in the address |
| 0.19.1 | New token on the page made no token (fixed) |
| 0.19.2 | unit tests in CI (ASan, UBSan), pure logic moved out of firmware files |
| 0.20.0 | HA flash, Power-on behavior, Maximum output, Identify (HA and the page) |
| 0.20.1 | Identify on the Status tab |

## Conventions

Conventional Commits, one feature per commit, `CHANGELOG.md` per release, docs updated in the same commit.

## Known debt

The production gaps in SPEC-0001; SMP over UDP is unreliable on weak Wi-Fi; no automated tests.
