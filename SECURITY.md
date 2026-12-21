# Security policy

## Supported versions

Only the latest release (see [VERSION](VERSION) and GitHub Releases) gets fixes. Update
through Home Assistant (firmware update entity) or `west flash`.

## The Node core

The Node core (Wi-Fi, Setup mode, Configuration page, FOTA, SMP, MQTT) comes from
[g2labs-zephyr-node-core](https://github.com/grzegorz-grzeda/g2labs-zephyr-node-core);
flaws in that code are reported there:
[SECURITY.md](https://github.com/grzegorz-grzeda/g2labs-zephyr-node-core/blob/main/SECURITY.md).
Flaws in zled's own code (light, effects, relays, climate sensor, their settings, entities and
HTTP API) are reported here.

## Reporting a vulnerability

Report privately through GitHub: **Security → Report a vulnerability** on this repository
(private advisory). Do not open a public issue. Expect an acknowledgement within 7 days.

Include: firmware version, board, steps to reproduce, impact.

## Signing keys

- **Production key** `home-fw-signing-a` (ECDSA P-256, home-network ADR-0007 and ADR-0009):
  the production MCUboot (`mcuboot-vX.Y.Z.bin`, from 1.0.0) boots only images signed with it. Its
  public half is `keys/home-fw-signing-a.pub.pem` (SHA-256 of the DER key
  `454c1cbb664c521456d5a0b131070554f734653f0176e10ef478ec5f27f09fa8`). The private half lives
  only in the owner's password vault (KeePassXC); it is never in this repo, in CI or on a
  build machine's disk. The owner signs each release locally with
  `scripts/sign_release.py`, which keeps the key in a RAM file (`/dev/shm`) only while signing.
- **Development key**: MCUboot's public `root-ec-p256.pem`. Anyone can sign images for it. Only
  the bench variant uses it (`sysbuild-dev.conf`, release assets `mcuboot-dev-vX.Y.Z.bin` and
  `zephyr-ha-led-vX.Y.Z.dev-signed.bin`): never flash its MCUboot on a production Node.

Rotation, leak or loss (home-network ADR-0009): report a suspected leak as above. There is
no spare key in MCUboot, so recovery is a new key `home-fw-signing-b` (new public half in
`keys/`, `sysbuild.conf`, `scripts/mcuboot_image.py` `PRODUCTION_KEY_FP`, this file), a MAJOR
release and a USB reflash of MCUboot on every Node; the key is shared by all of the owner's
home MCUboot Nodes, so all of them move. Until then a leaked key lets anyone on the LAN install
images (SMP and HTTP FOTA are unauthenticated, ISSUE-0005).

## Status

The firmware is used privately and is not placed on the EU market. Before it is, the
Cyber Resilience Act duties (vulnerability handling, reporting, SBOM, secure updates) apply;
the gap list is [SPEC-0001](docs/specs/0001-production-readiness-baseline.md). Known gaps
today: plaintext MQTT and HTTP, unauthenticated SMP, no secure boot or flash encryption.
