---
id: SPEC-0002
type: spec
title: AHT20 + BMP280 climate module
status: in-progress
group: sensors
related: [arch/overview, agent/development]
created: 2026-12-22
updated: 2026-12-22
source: owner, 2026-12-22 (a combined AHT20 + BMP280 board for iot-06 and iot-11)
---

# SPEC-0002: AHT20 + BMP280 climate module

## Problem

zled reads temperature and humidity only from a Sensirion SHT3x. The owner has a common combined module (AHT20 + BMP280 on one board, one I2C bus) and wants it on both boards (iot-06, then iot-11), with air pressure in Home Assistant.

## Goals / Non-goals

Goals: the same image finds an SHT3x, an AHT20 and/or a BMP280 on I2C0 at boot; temperature and humidity keep their entities and topic; pressure is a new entity.
Non-goals: sea-level pressure (HA can derive it), a pressure offset, the BMP280's temperature, the BME280's humidity, other buses or pins.

## Requirements

- I2C0 as today (SDA GPIO6, SCL GPIO7, 100 kHz). Devicetree declares SHT3x 0x44/0x45, AHT20 0x38 (`aosong,aht20`) and BMP280 0x76/0x77 (`bosch,bme280`, which drives the BMP280); Zephyr's drivers mark the absent ones not ready.
- Temperature and humidity source, first found: SHT3x 0x44, SHT3x 0x45, AHT20. Offsets `app/t_offset`/`h_offset` and `app/th_interval` apply as before.
- Pressure from the first BMP280 found (0x76, 0x77), read in the same work item, forced mode (no self-heating between reads), hPa with one decimal, no offset.
- `<base>/climate` (retained) carries the readings there are: `{"temperature":…,"humidity":…,"pressure":…}`; keys of a missing sensor are left out.
- HA: Temperature and Humidity unchanged (same `unique_id`s) when a T/RH sensor is there; new `sensor` Pressure (`_pressure`, device class `atmospheric_pressure`, `hPa`, `measurement`, precision 1) only with a BMP280. Diagnostics gain `"pressure"`.
- Sensor tab and shell `climate` name the chips found; without any, they list pins and addresses.
- New entity = MINOR: release v1.1.0.

## Acceptance criteria

- [ ] ISSUE-0007 done.
- [ ] iot-06 and iot-11 run v1.1.0 (owner-signed) with the module, readings in HA.
