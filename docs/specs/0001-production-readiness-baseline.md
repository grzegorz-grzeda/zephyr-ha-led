---
id: SPEC-0001
type: spec
title: Production readiness baseline
status: ready
group: security
related: [arch/overview, topic/product, ADR-0001, ADR-0003]
created: 2026-12-08
updated: 2026-12-21
source: bootstrap 2026-12-08; gaps named in the development sessions
---

# SPEC-0001: Production readiness baseline

The gaps between this showcase and the owner's IoT defaults (secure boot, signed firmware, per-device identity, secured CI and keys, SBOM, FOTA with rollback). FOTA with rollback, downgrade prevention and the SBOM are done; this spec tracks the rest.

## Problem

Before 1.0.0 anyone could sign an image (public development key); 1.0.0 moved MCUboot to the production key `home-fw-signing-a` (ISSUE-0001). Secrets sit in plain flash, the LAN sees MQTT and the admin password in clear text, SMP accepts uploads from anyone, and nothing is tested automatically.

## Goals / Non-goals

Goals: close each gap in its own release without breaking the SemVer contract where avoidable. Non-goals: certification, a cloud backend.

## Requirements

- Images signed with the production key `home-fw-signing-a`, whose private half is only in the owner's password vault (home-network ADR-0009); CI never holds it, the owner signs each release locally (`scripts/sign_release.py`). Build provenance before signing: ISSUE-0006.
- Every merge builds and runs unit tests.
- MQTT over TLS with a per-device identity; the configuration page over HTTPS or equivalent.
- Secure boot and flash encryption validated on a spare board first (eFuses are one-way).
- No unauthenticated image upload path.

## Rollout

ISSUE-0002 first (tests catch regressions in the rest), then ISSUE-0001, ISSUE-0005, ISSUE-0003, ISSUE-0004. Key changes and TLS are MAJOR if existing boards need USB or re-provisioning.

## Acceptance criteria

- [ ] ISSUE-0001 .. ISSUE-0006 done.
- [ ] `docs/architecture/overview.md` security table has no open gap.

## Risks / Open questions

- ~~Where the signing key lives and how it is rotated~~: decided in home-network ADR-0009 (password vault; a leak or loss means a new key `-b` and a USB reflash of every Node).
- TLS memory cost on the ESP32-C6 next to Wi-Fi and the HTTP server.
