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

## Status

The firmware is used privately and is not placed on the EU market. Before it is, the
Cyber Resilience Act duties (vulnerability handling, reporting, SBOM, secure updates) apply;
the gap list is [SPEC-0001](docs/specs/0001-production-readiness-baseline.md). Known gaps
today: MCUboot development signing key, plaintext MQTT and HTTP, no secure boot or flash
encryption.
