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

/* Runtime configuration, from settings ("app/..."), defaults from Kconfig. */
struct app_config {
	char mqtt_host[64];
	uint16_t mqtt_port;
	char mqtt_user[32];
	char mqtt_pass[64];
	char topic_prefix[32];
	char discovery_prefix[32];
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
	char fw_url[128];          /* HTTP FOTA image, e.g. served by HA's /local/ */
	char ntp_server[64];       /* asked after the DHCP-offered one; "" = none */
	char tz[48];               /* POSIX TZ string */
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
/* Store a short value as a string: app/<key> = <val>. */
int app_config_save(const char *key, const char *val);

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
/* Set and store the output cap (1-100 %), applied at once. */
int led_set_max_pct(uint8_t pct);
/* Pins the LED data may go to; the first is the board's own LED (default). */
const uint8_t *led_pins(size_t *count);
bool led_pin_valid(int pin);
/* Set and store the LED data pin, applied at once; -EINVAL unless in led_pins(). */
int led_set_pin(uint8_t pin);
/* Set and store the number of LEDs (1..LED_COUNT_MAX), applied at once. */
int led_set_count(uint16_t n);
/* Set and store the default fade (0-60000 ms). */
int led_set_default_fade(uint16_t ms);
/* Set and store the effect speed (10-400 %) and direction, applied at once. */
int led_set_speed(uint16_t pct);
int led_set_reverse(bool reverse);
/* Set and store the light's power-on policy (enum boot_policy). */
int led_set_boot(uint8_t policy);

/* Relays (GPIO outputs from zephyr,user relay-gpios); boot state per policy. */
int relay_init(void);
int relay_count(void);
bool relay_get(int idx);
int relay_set(int idx, bool on);
/* Switch on for `seconds` (0 = the relay's auto-off, if any), then off. */
int relay_on_for(int idx, uint32_t seconds);
/* Set and store a relay's auto-off (0 = never, max 86400 s). */
int relay_set_auto(int idx, uint32_t seconds);

/* Climate (climate.c): optional SHT3x on I2C0, readings in tenths. */
struct climate {
	bool ok;    /* a reading is there */
	int32_t t;  /* °C × 10 */
	int32_t h;  /* %RH × 10 */
};
int climate_init(void); /* -ENODEV without a sensor */
bool climate_present(void);
struct climate climate_get(void);
int climate_set_interval(uint16_t s);
int climate_set_offsets(int16_t t, int16_t h);
/* "-1.5" ↔ -15; parse accepts at most one decimal, checks min..max (tenths). */
int climate_format(char *buf, size_t size, int32_t tenths);
int climate_parse_tenths(const char *s, int32_t min, int32_t max, int32_t *out);

/* Wall clock (clock.c): SNTP into the realtime clock, local time from app/tz. */
struct clock_local {
	int year, month, day, hour, min, sec;
	int wday;       /* 0 = Sunday */
	int32_t offset; /* seconds east of UTC, daylight saving included */
	char zone[8];   /* "CET", "CEST" */
};
int clock_init(void);
int clock_now(int64_t *t);       /* Unix time; -EAGAIN until the first sync */
int clock_synced_at(int64_t *t); /* when the last sync was; -EAGAIN before */
int clock_local(int64_t t, struct clock_local *out);
int clock_format(char *buf, size_t size, int64_t t); /* "2026-12-08 14:03:05 CET" */
int clock_iso(char *buf, size_t size, int64_t t);    /* "2026-12-08T14:03:05+01:00" */
bool clock_tz_valid(const char *s);
void clock_sync_now(void);
int clock_set_server(const char *host); /* "" = DHCP's only; stored */
int clock_set_tz(const char *tz);       /* -EINVAL unless a POSIX TZ string; stored */

/* BOOT button: short press toggles the light, 10 s hold = factory reset. */
int button_init(void);

/* Health (health.c): task watchdog and image confirmation. */
int health_init(void);
int health_wdt_add(uint32_t timeout_ms, const char *name); /* channel or < 0 */
const char *health_wdt_task(void); /* task that starved before this boot, or NULL */
void health_image_ok(void); /* confirm a new image: it reached the broker */
/* Planned restart: Home Assistant is told first (MQTT "offline"), then reboot. */
FUNC_NORETURN void app_reboot(const char *why);

void wifi_start(void);

/* Setup mode (provision.c): open AP + captive portal when no Wi-Fi is stored. */
int provision_start(void);
bool provision_active(void);

/* Configuration page (web.c). */
int web_start(void);
void web_set_admin(const char *pass); /* from settings app/admin */
void web_set_token(const char *token); /* from settings app/api_token */

void mqtt_ha_start(void);
/* Tell the MQTT side the LED changed locally (shell), so it republishes. */
void mqtt_ha_state_changed(void);
void mqtt_ha_relay_changed(int idx);
void mqtt_ha_relay_auto_changed(int idx);
void mqtt_ha_settings_changed(void); /* effect speed/direction, cap, power-on policy */
void mqtt_ha_climate_changed(void);  /* new temperature/humidity reading */
void mqtt_ha_clock_changed(void);    /* first sync or new zone: republish diag */
/* Publish "offline" (retained) and disconnect cleanly, at most 3 s; no reconnect after. */
void mqtt_ha_going_down(void);
/* FOTA progress for HA's update entity: 0-100 %, -1 = done or failed. */
void mqtt_ha_fota_progress(int pct);

/* HTTP FOTA (fota.c): download `url` (NULL = app/fw_url) to slot 1, test-boot it. */
int fota_start(const char *url);

#endif
