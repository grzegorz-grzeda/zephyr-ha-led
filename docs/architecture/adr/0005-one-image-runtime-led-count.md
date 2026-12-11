---
id: ADR-0005
type: adr
title: One image for every board: mirrored LED pins and a runtime LED count
status: superseded
group: firmware
related: [arch/overview]
created: 2026-12-08
updated: 2026-12-11
source: decided in development (v0.12.0)
---

# ADR-0005: One image for every board: mirrored LED pins and a runtime LED count

> Superseded in part by [ADR-0006](0006-runtime-led-data-pin.md) (v0.17.0): the data now goes to one chosen pin. The runtime LED count stands.

## Context

A second board drives a 60-LED strip while the first has only its own LED. Per-board builds (overlays, variants) mean several release files, a choice in HA and a way to flash the wrong one.

## Decision

The I2S data goes through the GPIO matrix to both GPIO8 (board LED) and GPIO22 (strip pin). Devicetree `chain-length` is the maximum (300, `LED_COUNT_MAX`); the number in use is the setting `app/led_count` (shell `led count`, configuration page). The driver always sends 300 pixels; those past the count are black.

## Consequences

- One release file, one HA automation, any board.
- The board LED repeats the strip's first pixel.
- A 300-pixel frame takes about 10 ms of the system work queue every 30 ms tick.
- A strip longer than 300 needs a MINOR bump of `chain-length` and `LED_COUNT_MAX` together.
