---
id: ADR-0001
type: adr
title: MCUboot with swap using offset and downgrade prevention
status: done
group: firmware
related: [arch/overview]
created: 2026-12-08
updated: 2026-12-21
source: decided in development (v0.1.0, v0.9.0)
---

# ADR-0001: MCUboot with swap using offset and downgrade prevention

## Context

The device updates itself over the network and must survive a bad image. The ESP32-C6 has no external RAM for a full image and the flash has room for two 1.75 MB slots.

## Decision

MCUboot via sysbuild, swap using offset (no scratch partition), signature check, and `CONFIG_MCUBOOT_DOWNGRADE_PREVENTION` (an image older than the running one is erased from slot 1; equal versions pass, so a re-install and a revert after a failed test still work). The app also refuses older images before downloading (`fota.c`). Images are signed with MCUboot's public development key until ISSUE-0001.

## Consequences

- The bootloader itself only changes over USB; a board needs `mcuboot-v*.bin` at offset 0 once to get a new bootloader feature.
- A swap takes about 25 s before the app starts: it looks like missing uptime, not a reboot.
- Changing the mode or the partition table is a MAJOR release (USB re-flash, settings layout).

## Update (Node core migration)

The Node core's sysbuild defaults now add `CONFIG_MCUBOOT_DOWNGRADE_PREVENTION` (zled's `sysbuild/mcuboot.conf` is gone; the MCUboot configuration is unchanged) and its HTTP FOTA refuses older images (zled's `fota.c` moved there). zled keeps RSA-2048 with the development key (`sysbuild.conf`), which the boards' MCUboot requires.

## Update 2026-12-21 (1.0.0, production key)

MCUboot is ECDSA P-256 (the Node core's sysbuild default) and trusts only the production key `home-fw-signing-a` (home-network ADR-0009; ISSUE-0001); the RSA-2048 development key above is gone from production builds. The app is built unsigned and the owner signs each release (`scripts/sign_release.py`). The bench variant (`sysbuild-dev.conf`) trusts MCUboot's ECDSA dev key. Swap mode, partitions and downgrade prevention are unchanged; the key change needs the one-time USB reflash (MAJOR, README "From 0.x to 1.x").
