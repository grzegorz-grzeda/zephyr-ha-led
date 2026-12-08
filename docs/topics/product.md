---
id: topic/product
type: topic
title: Product: what zephyr-ha-led is and for whom
status: ready
group: product
related: [arch/overview, SPEC-0001]
created: 2026-12-08
updated: 2026-12-08
source: bootstrap 2026-12-08 (answers known from the development sessions)
---

# Product

A Zephyr RTOS showcase: an ESP32-C6 board that is a Home Assistant RGB light (board LED or a WS2812B strip) with four relay outputs, configured from a phone and updated from Home Assistant. Public on GitHub under Apache-2.0, built for the owner's house and as a reference for the owner's own IoT products.

## Decisions

| Topic | Decision |
|---|---|
| Git policy | commit straight to `main` (owner's default) |
| Commercial intent | internal / showcase, not sold |
| SemVer contract | stored configuration, MQTT topics and HA entity ids, flash layout, bootloader (see `CLAUDE.md`) |
| Distribution | GitHub releases built by CI; devices update through Home Assistant (ADR-0002) |
| Compliance | no personal data (GDPR n/a); not placed on the EU market, so CRA does not apply yet. The CRA-shaped gaps are kept visible in SPEC-0001 because the owner's products will reuse this code |
| Docs language | English |

## Scope

In: one ESP32-C6 board type (MuseLab nanoESP32-C6), WS2812 LEDs, GPIO relays, Wi-Fi, MQTT + HA discovery, OTA updates, local configuration.
Out: other chips, Matter/Thread, cloud services, a vendor app.
