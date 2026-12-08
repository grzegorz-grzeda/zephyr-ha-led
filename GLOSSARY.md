# Glossary

- **Device ID**: the chip's hardware ID (Wi-Fi MAC) in lowercase hex; names topics, HA entity and mDNS host.
- **Discovery**: Home Assistant MQTT discovery; the retained config message that creates the light entity.
- **Effect**: an animation rendered on the device (e.g. Rainbow), chosen from HA's effect list.
- **FOTA**: firmware update over the network: SMP upload from a PC or HTTP download from HA into slot 1, MCUboot swap, confirm after MQTT.
- **Relay**: one of the four GPIO outputs driving an SSR input; a switch in Home Assistant.
- **SMP**: Simple Management Protocol (MCUmgr), here over UDP port 1337.
- **Default fade**: the transition used when a command gives none (`app/fade_ms`).
- **Gamma correction**: maps perceived level to LED duty (gamma 2.2), so equal steps look equal.
- **Transition**: a fade of color (through HSV) and brightness from what is shown to the new state.
- **Stored network**: Wi-Fi credentials saved with `wifi cred add`, used for auto-connect.
- **Boot policy**: what an output does at power-on: `off`, `on` or `last` (as before the reboot).
- **Diagnostics**: link and health values (RSSI, IP, uptime, reset cause) shown as HA diagnostic sensors.
- **Auto-off**: a relay's stored timer; switched on, it turns itself off after this many seconds.
- **Factory reset**: erasing the settings partition (Wi-Fi, MQTT, saved state) with a 10 s BOOT hold.
- **Image confirmation**: marking a new MCUboot image permanent; done after the first MQTT connection.
- **Task watchdog**: per-task deadlines (system work queue, MQTT thread) that reboot the device when missed.
- **Downgrade prevention**: MCUboot refuses an image with a lower version than the running one.
- **SBOM**: software bill of materials, SPDX files from `west spdx`, attached to each release.
