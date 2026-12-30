---
id: ISSUE-0007
type: issue
title: Read an AHT20 and a BMP280, publish pressure
status: in-progress
spec: SPEC-0002
group: sensors
related: [arch/overview]
created: 2026-12-22
updated: 2026-12-30
---

# ISSUE-0007: Read an AHT20 and a BMP280, publish pressure

## Acceptance criteria

- [ ] Overlay declares `aosong,aht20` @0x38 and `bosch,bme280` @0x76/0x77; `prj.conf` puts the BME280 driver in forced mode.
- [ ] `climate.c` picks the T/RH sensor (SHT3x first, then AHT20) and the BMP280 independently; `struct climate` carries pressure (hPa × 10).
- [ ] `<base>/climate` JSON built by pure code (`tenths.c`), unit-tested for every sensor combination.
- [ ] HA Pressure entity only with a BMP280 (unit test); Temperature/Humidity Discovery unchanged (goldens).
- [ ] Sensor tab note and shell name the chips; tab test updated.
- [ ] Twister green; production and dev builds link.
- [ ] Bench check on iot-06's USB: `climate` prints all three readings, `zled/<id>/climate` and HA follow.
- [ ] README, CHANGELOG, overview, development guide, GLOSSARY in step.

## Test plan

Unit: `climate_json()` for T/RH only, pressure only, both, none; Discovery with/without the BMP280. Hardware: module on GPIO6/7, 3.3 V, restart, `climate` on the console, `mosquitto_sub zled/+/climate`.

## Log

- 2026-12-30: v1.1.0-rc.1 (owner-signed pre-release) on iot-06 over SMP, confirmed after MQTT; without the module `climate` prints `no climate sensor`, the Node runs as before. Module check still open.

## Out of scope

Sea-level pressure, pressure offset, other I2C pins.
