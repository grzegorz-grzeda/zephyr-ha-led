---
id: ADR-0006
type: adr
title: LED data on one pin chosen at runtime
status: done
group: firmware
related: [arch/overview, ADR-0005]
created: 2026-12-11
updated: 2026-12-11
source: owner's request 2026-12-11 (v0.17.0)
---

# ADR-0006: LED data on one pin chosen at runtime

## Context

ADR-0005 mirrored the WS2812 data to GPIO8 (board LED) and GPIO22 (strip). The board LED then repeated the strip's first pixel, and a strip could only hang on GPIO22.

## Decision

Devicetree routes the I2S data to GPIO8 only. At boot, and on a change, `led.c` moves it through the GPIO matrix (`pinctrl_configure_pins`) to `app/led_pin`, one of 8, 22, 0, 1, 2, 3, 10, 11, 23 (no strapping, I2C, USB, UART, relay or flash pins). Before the move it sends a black frame, because WS2812s keep their last color, then drives the old pin low. A device without `app/led_pin` and with more than one LED stores 22 once (it had a strip on 22 under ADR-0005); otherwise the default is 8.

## Consequences

- Only the chosen pin carries data; the board LED is dark with a strip elsewhere.
- Still one image for every board; the pin is a setting (page, shell, `settings`).
- The pin list is in code: a new board layout means a new list.
