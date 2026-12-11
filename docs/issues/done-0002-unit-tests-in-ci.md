---
id: ISSUE-0002
type: issue
title: Unit tests on native_sim, run by twister in CI
status: done
spec: SPEC-0001
group: quality
related: [agent/development]
created: 2026-12-08
updated: 2026-12-11
---

# ISSUE-0002: Unit tests on native_sim, run by twister in CI

Automated tests for the pure logic, so changes stop depending on hardware checks alone.

## Acceptance criteria

- [x] ztest suites for: configuration form parsing (`form.c`: decoding, field limit, numbers, CSRF, Origin/Referer), URL parsing and image header check (`fota_image.c`), boot policies (`policy.c`), LED output math, color fades and every effect with `led_count` 1, 2, 3, 8, 60 and 300 (`led_fx.c`, under ASan/UBSan), POSIX TZ against glibc at every daylight-saving change of 15 zones (`tz.c`), decimal parsing (`tenths.c`), the progress bar (`progress.c`). `validate()` itself stays in `web.c` (it reads the running config); each check it makes is tested on its own.
- [x] `west twister -T tests -p native_sim/native/64` passes locally and in CI on every push (job `test`; a release needs it).
- [x] Regressions from this project's history are covered: a trailing newline in a form body, CSRF token checks, an older image header.

## Test plan

Split the pure functions behind small headers so they build for `native_sim` without Wi-Fi or I2S.

## Notes for the agent

Keep the device code paths unchanged; only move functions. `twister-out*/` is already ignored.

## Out of scope

Hardware-in-the-loop tests.
