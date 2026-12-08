/* SPDX-License-Identifier: Apache-2.0 */
#ifndef APP_H_
#define APP_H_

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Runtime configuration, from settings ("app/..."), defaults from Kconfig. */
struct app_config {
	char mqtt_host[64];
	uint16_t mqtt_port;
	char mqtt_user[32];
	char mqtt_pass[64];
	char topic_prefix[32];
	char discovery_prefix[32];
	uint8_t led_max_pct; /* 1-100, caps the physical output */
	uint16_t led_fade_ms; /* fade when a command gives no transition */
	uint8_t led_boot;     /* boot policy, enum boot_policy */
	uint8_t relay_boot[8];
};

/* What a light or relay does at power-on. */
enum boot_policy {
	BOOT_OFF,
	BOOT_ON,
	BOOT_LAST, /* as before the reboot */
};

extern struct app_config app_cfg;

/* Lowercase hex hardware ID, stable per chip. */
const char *app_device_id(void);
int app_config_init(void);
/* Store a boot policy: key "led_boot" or "relay<n>_boot". */
int app_config_save_policy(const char *key, uint8_t policy);

const char *boot_policy_name(uint8_t p);
int boot_policy_parse(const char *s); /* policy, or -EINVAL */
bool boot_policy_apply(uint8_t policy, bool last);

/* Saved state (state.c): last values, and a hook to save after changes. */
struct led_state;
bool state_saved_light(struct led_state *s);
bool state_saved_relay(int idx);
void state_changed(void);

/* Diagnostics (diag.c). */
void diag_init(void);
const char *diag_reset_cause(void);
int diag_json(char *buf, size_t size);

struct led_state {
	bool on;
	uint8_t brightness;
	uint8_t r, g, b;
	uint8_t effect; /* index into the effect list, 0 = None */
};

int led_init(void);
struct led_state led_get(void);
/* Set `s` with the default fade (app/fade_ms). */
int led_set(const struct led_state *s);
/* Fade from what is shown now to `s` over `transition_ms` (0 = at once). */
int led_set_fade(const struct led_state *s, uint32_t transition_ms);
int led_effect_count(void);
const char *led_effect_name(int idx);
int led_effect_find(const char *name); /* index, or -ENOENT */
/* Set and store the output cap (1-100 %), applied at once. */
int led_set_max_pct(uint8_t pct);
/* Set and store the default fade (0-60000 ms). */
int led_set_default_fade(uint16_t ms);

/* Relays (GPIO outputs from zephyr,user relay-gpios); boot state per policy. */
int relay_init(void);
int relay_count(void);
bool relay_get(int idx);
int relay_set(int idx, bool on);

void wifi_start(void);

void mqtt_ha_start(void);
/* Tell the MQTT side the LED changed locally (shell), so it republishes. */
void mqtt_ha_state_changed(void);
void mqtt_ha_relay_changed(int idx);

#endif
