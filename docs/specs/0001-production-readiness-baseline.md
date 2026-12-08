---
id: SPEC-0001
type: spec
title: Production readiness baseline
status: ready
group: security
related: [arch/overview, topic/product, ADR-0001, ADR-0003]
created: 2026-12-08
updated: 2026-12-08
source: bootstrap 2026-12-08; gaps named in the development sessions
---

# SPEC-0001: Production readiness baseline

The gaps between this showcase and the owner's IoT defaults (secure boot, signed firmware, per-device identity, secured CI and keys, SBOM, FOTA with rollback). FOTA with rollback, downgrade prevention and the SBOM are done; this spec tracks the rest.

## Problem

Anyone can sign an image (public development key), secrets sit in plain flash, the LAN sees MQTT and the admin password in clear text, SMP accepts uploads from anyone, and nothing is tested automatically.

## Goals / Non-goals

Goals: close each gap in its own release without breaking the SemVer contract where avoidable. Non-goals: certification, a cloud backend.

## Requirements

- Images signed with a private key held only by CI (and an offline backup).
- Every merge builds and runs unit tests.
- MQTT over TLS with a per-device identity; the configuration page over HTTPS or equivalent.
- Secure boot and flash encryption validated on a spare board first (eFuses are one-way).
- No unauthenticated image upload path.

## Rollout

ISSUE-0002 first (tests catch regressions in the rest), then ISSUE-0001, ISSUE-0005, ISSUE-0003, ISSUE-0004. Key changes and TLS are MAJOR if existing boards need USB or re-provisioning.

## Acceptance criteria

- [ ] ISSUE-0001 .. ISSUE-0005 done.
- [ ] `docs/architecture/overview.md` security table has no open gap.

## Risks / Open questions

- Where the signing key lives (GitHub secret vs. hardware token) and how it is rotated.
- TLS memory cost on the ESP32-C6 next to Wi-Fi and the HTTP server.
