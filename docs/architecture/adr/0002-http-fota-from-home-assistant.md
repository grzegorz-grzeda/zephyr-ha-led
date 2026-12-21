---
id: ADR-0002
type: adr
title: Firmware updates over HTTP from Home Assistant
status: done
group: firmware
related: [arch/overview]
created: 2026-12-08
updated: 2026-12-21
source: decided in development (v0.8.0)
---

# ADR-0002: Firmware updates over HTTP from Home Assistant

## Context

Home Assistant shows an update entity and an **Install** button. The device could fetch releases straight from GitHub over HTTPS, but that needs the CA chain in firmware, and GitHub moves CAs; a stale chain bricks updates in the field.

## Decision

HA downloads the release asset into `/config/www/zled/` (Downloader integration, automation in `README.md`); **Install** sends `install` on MQTT and the device fetches `app/fw_url` over plain HTTP on the LAN, writes slot 1, test-boots and confirms after reaching the broker (ADR-0004). Integrity comes from the MCUboot signature, not from the transport.

## Consequences

- No CA bundle and no TLS in the FOTA path; works offline once HA has the file.
- Anyone who can serve that URL can offer an image, so the signing key matters: from 1.0.0 MCUboot boots only images signed with the production key `home-fw-signing-a`, which the owner applies locally (ISSUE-0001, home-network ADR-0009). HA downloads the owner-signed image `zephyr-ha-led-vX.Y.Z.signed.bin`, and only from a published release (`releases/latest` skips the drafts CI makes).
- One image for every board (ADR-0005), so one file in `/local/zled/`.
