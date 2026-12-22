/* SPDX-License-Identifier: Apache-2.0 */
#ifndef APP_H_
#define APP_H_

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <zephyr/toolchain.h>

/* Longest strip the firmware drives (devicetree chain-length). */
#define LED_COUNT_MAX 300
/* Effect speed in percent of normal. */
#define LED_SPEED_MIN 10
#define LED_SPEED_MAX 400
/* Climate sensor: read interval (s), offsets in tenths (°C, %RH). */
#define TH_INTERVAL_MIN   10
#define TH_INTERVAL_MAX   3600
#define TH_T_OFFSET_MAX   100
#define TH_H_OFFSET_MAX   200

/* Defaults of the Fields (fields.c). */
#define LED_MAX_PCT_DEFAULT 100
#define LED_COUNT_DEFAULT   1
#define LED_PIN_DEFAULT     8 /* the board's own LED */
#define LED_FADE_MS_DEFAULT 500
#define LED_SPEED_DEFAULT   100
#define TH_INTERVAL_DEFAULT 30

/*
 * The Application's settings ("app/<key>"), Node core Fields declared in fields.c. They are
 * stored with node_config_set() (or app_config_set_num()); the Field's on_change hook then
 * applies the new value at once.
 */
struct app_config {
	uint8_t led_max_pct; /* 1-100, caps the physical output */
	uint16_t led_count;  /* LEDs in use, 1..LED_COUNT_MAX */
	uint8_t led_pin;     /* GPIO with the LED data, one of led_pins() */
	uint16_t led_fade_ms; /* fade when a command gives no transition */
	uint16_t led_speed;   /* effect speed, LED_SPEED_MIN..MAX % */
	bool led_reverse;     /* effects run from the other end */
	uint8_t led_boot;     /* boot policy, enum boot_policy */
	uint8_t relay_boot[8];
	uint32_t relay_auto_s[8]; /* auto-off after this many seconds, 0 = never */
	uint16_t th_interval_s;    /* climate sensor read interval */
	int16_t t_offset, h_offset; /* added to readings, tenths of °C and %RH */
};

/* What a light or relay does at power-on. */
enum boot_policy {
	BOOT_OFF,
	BOOT_ON,
	BOOT_LAST, /* as before the reboot */
};

extern struct app_config app_cfg;

/* node_config_set(key, "<v>"): checked, stored, then applied by the Field's on_change hook. */
int app_config_set_num(const char *key, long v);

const char *boot_policy_name(uint8_t p);
int boot_policy_parse(const char *s); /* policy, or -EINVAL */
bool boot_policy_apply(uint8_t policy, bool last);

/* Saved state (state.c): last values, and a hook to save after changes. */
struct led_state;
bool state_saved_light(struct led_state *s);
bool state_saved_relay(int idx);
void state_changed(void);

struct led_state {
	bool on;
	uint8_t brightness;
	uint8_t r, g, b;
	uint8_t effect; /* index into the effect list, 0 = None */
	uint16_t progress; /* Progress effect: tenths of a percent, 0-1000 */
};

int led_init(void);
struct led_state led_get(void);
/* Set `s` with the default fade (app/fade_ms). */
int led_set(const struct led_state *s);
/* Fade from what is shown now to `s` over `transition_ms` (0 = at once). */
int led_set_fade(const struct led_state *s, uint32_t transition_ms);
/* Blink `look`'s color and brightness (white if black) for `ms`, then show the
 * light as it is; the state does not change. A command ends it early. */
int led_flash(const struct led_state *look, uint32_t ms);
/* Identify (HA button, the page): blink white for 2 s. */
int led_identify(void);
int led_effect_count(void);
const char *led_effect_name(int idx);
int led_effect_find(const char *name); /* index, or -ENOENT */

/* The light as JSON (light_json.c), for MQTT and the HTTP API. Apply parses
 * `buf` in place, sets the light and tells MQTT; on error nothing changes and
 * `err` (may be NULL) says why. */
int light_json_apply(char *buf, size_t len, const char **err);
int light_json_state(char *buf, size_t size);
/*
 * Apply a setting at once (the on_change hooks of fields.c call these after the Field is
 * stored; they store nothing themselves).
 */
int led_set_max_pct(uint8_t pct); /* output cap, 1-100 % */
/* Move the LED data to `pin` now (the led_pin Field's check, before it is stored): -EINVAL
 * unless in led_pins(), < 0 if the hardware refused; before led_init() it only checks. */
int led_set_pin(uint8_t pin);
int led_set_count(uint16_t n);    /* number of LEDs, 1..LED_COUNT_MAX */
int led_set_speed(uint16_t pct);  /* effect speed, 10-400 % */
int led_set_reverse(bool reverse);
int led_set_boot(uint8_t policy); /* the light's power-on policy (enum boot_policy) */
/* Pins the LED data may go to; the first is the board's own LED (default). */
const uint8_t *led_pins(size_t *count);
bool led_pin_valid(int pin);

/* Relays (GPIO outputs from zephyr,user relay-gpios); boot state per policy. */
int relay_init(void);
int relay_count(void);
bool relay_get(int idx);
int relay_set(int idx, bool on);
/* Switch on for `seconds` (0 = the relay's auto-off, if any), then off. */
int relay_on_for(int idx, uint32_t seconds);
/* Apply a relay's auto-off (0 = never, max 86400 s; stored as app/relay<n>_auto). */
int relay_set_auto(int idx, uint32_t seconds);

/* Climate (climate.c): optional SHT3x or AHT20 (temperature, humidity) and BMP280
 * (pressure) on I2C0, readings in tenths. */
struct climate {
	bool ok;    /* a temperature/humidity reading is there */
	int32_t t;  /* °C × 10 */
	int32_t h;  /* %RH × 10 */
	bool p_ok;  /* a pressure reading is there */
	int32_t p;  /* hPa × 10 */
};
int climate_init(void); /* -ENODEV without any sensor */
bool climate_present(void);      /* a temperature/humidity sensor */
const char *climate_name(void);  /* its chip ("SHT3x", "AHT20"), NULL without one */
bool climate_has_pressure(void); /* a BMP280 */
struct climate climate_get(void);
/* Apply the read interval and offsets (stored as Fields): read again now. */
int climate_set_interval(uint16_t s);
int climate_set_offsets(int16_t t, int16_t h);
/* "-1.5" ↔ -15; parse accepts at most one decimal, checks min..max (tenths). */
int climate_format(char *buf, size_t size, int32_t tenths);
int climate_parse_tenths(const char *s, int32_t min, int32_t max, int32_t *out);
/* <base>/climate: {"temperature":..,"humidity":..,"pressure":..} with the readings there are.
 * Length, 0 with none, -ENOMEM if it does not fit. */
int climate_json(char *buf, size_t size, const struct climate *c);

/* Home Assistant (ha.c): the state changed, publish it (any thread, not an ISR). */
void ha_state_changed(void);    /* the light */
void ha_relays_changed(void);   /* a relay or its auto-off */
void ha_settings_changed(void); /* effect speed/direction, cap, power-on policy */
void ha_climate_changed(void);  /* new temperature/humidity/pressure reading */

#endif
