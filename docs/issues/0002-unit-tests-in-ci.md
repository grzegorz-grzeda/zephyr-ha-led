---
id: ISSUE-0002
type: issue
title: Unit tests on native_sim, run by twister in CI
status: ready
spec: SPEC-0001
group: quality
related: [agent/development]
created: 2026-12-08
updated: 2026-12-11
---

# ISSUE-0002: Unit tests on native_sim, run by twister in CI

Automated tests for the pure logic, so changes stop depending on hardware checks alone.

## Acceptance criteria

- [ ] ztest suites for (done: `tz.c` against glibc vectors, `progress.c`, `climate_parse_tenths` in `tenths.c`, boot policies in `policy.c`; open: `web.c`, `fota.c`, `led.c`): configuration form parsing and validation (`web.c`), URL parsing and image header check (`fota.c`), boot policies (`config.c`), LED output math and effect bounds with `led_count` 1 and 300 (`led.c`), POSIX TZ parsing and daylight-saving transitions (`tz.c`, today only an ad-hoc host test against glibc), decimal parsing (`climate_parse_tenths`).
- [x] `west twister -T tests -p native_sim/native/64` passes locally and in CI on every push (job `test`; a release needs it).
- [ ] Regressions from this project's history are covered: a trailing newline in a form body, CSRF token checks, an older image header.

## Test plan

Split the pure functions behind small headers so they build for `native_sim` without Wi-Fi or I2S.

## Notes for the agent

Keep the device code paths unchanged; only move functions. `twister-out*/` is already ignored.

## Out of scope

Hardware-in-the-loop tests.
