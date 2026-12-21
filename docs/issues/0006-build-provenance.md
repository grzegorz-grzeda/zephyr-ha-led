---
id: ISSUE-0006
type: issue
title: Build provenance checked before the owner signs
status: ready
spec: SPEC-0001
group: security
related: [ISSUE-0001]
created: 2026-12-21
updated: 2026-12-21
---

# ISSUE-0006: Build provenance checked before the owner signs

`scripts/sign_release.py` trusts that the draft release's `zephyr-ha-led-vX.Y.Z.bin` is what CI
built from the tagged commit: it checks `SHA256SUMS`, but whoever can write the draft (a leaked
GitHub token, a compromised workflow) can replace the payload and the sums together, and the
owner would sign it. Supply-chain provenance closes that gap.

## Acceptance criteria

- [ ] CI attests the release assets with `actions/attest-build-provenance` (SLSA provenance, Sigstore), pinned by commit; job permissions `id-token: write`, `attestations: write` only where needed.
- [ ] `scripts/sign_release.py`, before the key export: `gh attestation verify <asset> --repo <owner/repo> --signer-workflow <build.yml>` for the unsigned app, the imgtool args and the dev-signed image; refuses on any failure.
- [ ] It also checks the attestation's source commit equals the commit the tag `vX.Y.Z` points to (`git rev-parse vX.Y.Z^{commit}` in the local checkout, after `git fetch --tags`).
- [ ] Tests with a fake gh: missing or failing attestation refused; commit mismatch refused; both before keepassxc-cli runs.

## Notes for the agent

`gh attestation` needs gh 2.49 or later; the owner has 2.46 (Ubuntu package): the script must
check the version and say so. Do not implement before the owner has a newer gh.

## Out of scope

Reproducible builds; signing the MCUboot binary.
