---
id: ISSUE-0001
type: issue
title: Sign images with an own key held by CI
status: ready
spec: SPEC-0001
group: security
related: [ADR-0001, ADR-0002]
created: 2026-12-08
updated: 2026-12-08
---

# ISSUE-0001: Sign images with an own key held by CI

Replace MCUboot's public development key with an own key, as part of SPEC-0001.

## Acceptance criteria

- [ ] MCUboot built with the public half of the new key; CI signs with the private half from a GitHub secret.
- [ ] An image signed with the development key is rejected by a board with the new bootloader.
- [ ] Key generation, backup and rotation written in `docs/agents/development.md`.
- [ ] Both boards re-flashed over USB (bootloader change: MAJOR release).

## Test plan

Flash the new MCUboot + app on one board; FOTA an image signed with the old key: refused; with the new key: boots and confirms.

## Notes for the agent

`SB_CONFIG_BOOT_SIGNATURE_KEY_FILE` in `sysbuild.conf`; the key must never be committed. The owner creates the secret.

## Out of scope

Hardware secure boot (ISSUE-0004).
