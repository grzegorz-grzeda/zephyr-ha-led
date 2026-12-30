/* SPDX-License-Identifier: Apache-2.0 */
/*
 * zled's settings as Node core Fields (app/<key>): the keys, defaults, limits and stored text
 * of zled before the migration. Every key is writable over SMP, as smp_hooks.c allowed. A
 * change from the page, the shell, MQTT or SMP is stored by node_config_set() and applied at
 * once by the Field's on_change hook. No kernel or driver calls of its own: tests/unit builds it.
 */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <zephyr/devicetree.h>
#include <zephyr/dt-bindings/gpio/gpio.h>
#include <zephyr/sys/util.h>
#include <node/config.h>
#include <node/web.h>

#include "app.h"

#define W NODE_FF_SMP_WRITABLE

struct app_config app_cfg = {
	.led_max_pct = LED_MAX_PCT_DEFAULT,
	.led_fade_ms = LED_FADE_MS_DEFAULT,
	.led_count = LED_COUNT_DEFAULT,
	.led_pin = LED_PIN_DEFAULT,
	.led_speed = LED_SPEED_DEFAULT,
	.th_interval_s = TH_INTERVAL_DEFAULT,
	.led_boot = BOOT_LAST,
	/* relay_boot: all BOOT_OFF (0), never switch mains loads on by surprise */
};

int app_config_set_num(const char *key, long v)
{
	char val[12];

	snprintf(val, sizeof(val), "%ld", v);
	return node_config_set(key, val);
}

/* Boot policies, stored by name; the order of enum boot_policy (policy.c). */
static const char *const policies[] = {"off", "on", "last"};

/* A number Field with a hint and a hook (the NODE_FIELD_* macros take neither). */
#define NUM(_type, _key, _label, _var, _min, _max, _flags, _hint, _hook)                           \
	{.key = (_key), .label = (_label), .hint = (_hint), .ptr = &(_var),                        \
	 .size = sizeof(_var), .type = (_type), .flags = W | (_flags), .min = (_min),              \
	 .max = (_max), .on_change = (_hook)}

#define POLICY(_key, _var, _hook)                                                                  \
	{.key = (_key), .label = "At power-on", .ptr = &(_var), .size = sizeof(_var),             \
	 .type = NODE_FT_ENUM, .flags = W, .min = 0, .max = ARRAY_SIZE(policies) - 1,              \
	 .choices = policies, .n_choices = ARRAY_SIZE(policies), .on_change = (_hook)}

/* ---- Light ---- */

static void max_changed(const struct node_field *f)
{
	ARG_UNUSED(f);
	led_set_max_pct(app_cfg.led_max_pct);
}

static void count_changed(const struct node_field *f)
{
	ARG_UNUSED(f);
	led_set_count(app_cfg.led_count);
}

static void speed_changed(const struct node_field *f)
{
	ARG_UNUSED(f);
	led_set_speed(app_cfg.led_speed);
}

static void reverse_changed(const struct node_field *f)
{
	ARG_UNUSED(f);
	led_set_reverse(app_cfg.led_reverse);
}

static void boot_changed(const struct node_field *f)
{
	ARG_UNUSED(f);
	led_set_boot(app_cfg.led_boot);
}

/*
 * led_pin is the GPIO number, one of led_pins(): anything else is refused (kept on load). Once
 * the LED driver runs, the data moves to the new pin here, before the value is stored: a pin
 * the hardware refuses is refused like a bad value and nothing is stored. (Before led_init(),
 * on load, led_set_pin() only checks the pin.)
 */
static int pin_check(const struct node_field *f, const char *text)
{
	int pin = atoi(text);

	ARG_UNUSED(f);
	return led_pin_valid(pin) && led_set_pin((uint8_t)pin) == 0 ? 0 : -EINVAL;
}

static void pin_render(const struct node_field *f, struct node_html *out)
{
	size_t n;
	const uint8_t *pins = led_pins(&n);

	node_html_printf(out, "<label>%s<select name=%s>", f->label, f->key);
	for (size_t i = 0; i < n; i++) {
		node_html_printf(out, "<option value=%u%s>GPIO%u%s</option>", pins[i],
				 pins[i] == app_cfg.led_pin ? " selected" : "", pins[i],
				 i == 0 ? ", board LED" : pins[i] == 22 ? ", strip connector" : "");
	}
	node_html_printf(out, "</select><small>%s</small></label>", f->hint);
}

static const struct node_field_ui pin_ui = {.render = pin_render};

static void reverse_render(const struct node_field *f, struct node_html *out)
{
	bool rev = *(const bool *)f->ptr;

	node_html_printf(out,
			 "<label>%s<select name=%s><option value=0%s>From the start</option>"
			 "<option value=1%s>From the end</option></select></label>",
			 f->label, f->key, rev ? "" : " selected", rev ? " selected" : "");
}

static const struct node_field_ui reverse_ui = {.render = reverse_render};

NODE_FIELDS_DEFINE(app_g50_light, "Light", "Light",
	NUM(NODE_FT_UINT, "max_bri", "Maximum output (%)", app_cfg.led_max_pct, 1, 100, 0,
	    "Caps the LEDs; Home Assistant still shows 0-100 %.", max_changed),
	{.key = "led_pin", .label = "Data pin",
	 .hint = "Only this pin gets the data; the board LED stays dark on another.",
	 .ptr = &app_cfg.led_pin, .size = sizeof(app_cfg.led_pin), .type = NODE_FT_UINT,
	 .flags = W, .min = 0, .max = 30, .check = pin_check,
	 .ui = &pin_ui},
	NUM(NODE_FT_UINT, "led_count", "Number of LEDs", app_cfg.led_count, 1, LED_COUNT_MAX, 0,
	    "1 = a single LED, such as the board's. A strip: its length.", count_changed),
	NUM(NODE_FT_UINT, "fade_ms", "Default fade (ms)", app_cfg.led_fade_ms, 0, 60000, 0,
	    "When a command gives no transition.", NULL),
	NUM(NODE_FT_UINT, "fx_speed", "Effect speed (%)", app_cfg.led_speed, LED_SPEED_MIN,
	    LED_SPEED_MAX, 0, "100 = normal. Sunrise and Sunset take 10 min at 100 %.",
	    speed_changed),
	{.key = "fx_reverse", .label = "Effect direction", .ptr = &app_cfg.led_reverse,
	 .size = sizeof(app_cfg.led_reverse), .type = NODE_FT_BOOL, .flags = W, .min = 0,
	 .max = 1, .on_change = reverse_changed, .ui = &reverse_ui},
	POLICY("led_boot", app_cfg.led_boot, boot_changed));

/* ---- Relays: one card per relay of the devicetree (zephyr,user relay-gpios) ---- */

#define RELAYS DT_PROP_LEN_OR(DT_PATH(zephyr_user), relay_gpios, 0)
BUILD_ASSERT(RELAYS <= ARRAY_SIZE(app_cfg.relay_boot), "too many relays");

static void relay_auto_changed(const struct node_field *f)
{
	int idx = (int)((const uint32_t *)f->ptr - app_cfg.relay_auto_s);

	relay_set_auto(idx, app_cfg.relay_auto_s[idx]);
}

/* Each card names its output, from the devicetree: pin and polarity of relay-gpios. "GPIO<n>"
 * as on the ESP32-C6, which has one GPIO port. */
#define RELAY_PIN(node, prop, idx) DT_GPIO_PIN_BY_IDX(node, prop, idx),
#define RELAY_LOW(node, prop, idx) ((DT_GPIO_FLAGS_BY_IDX(node, prop, idx) & GPIO_ACTIVE_LOW) != 0),
#if RELAYS > 0
static const uint8_t relay_pins[] = {
	DT_FOREACH_PROP_ELEM(DT_PATH(zephyr_user), relay_gpios, RELAY_PIN)};
static const bool relay_low[] = {
	DT_FOREACH_PROP_ELEM(DT_PATH(zephyr_user), relay_gpios, RELAY_LOW)};

static void relay_note(struct node_html *out, int i)
{
	node_html_printf(out, "<p>Output GPIO%u, active %s.</p>", relay_pins[i],
			 relay_low[i] ? "low" : "high");
}
#endif

#define RELAY_FIELDS_(i, n)                                                                        \
	static void relay##n##_note(struct node_html *out)                                         \
	{                                                                                          \
		relay_note(out, i);                                                                \
	}                                                                                          \
	NODE_FIELDS_DEFINE_NOTE(app_g60_relay##n, "Relays", "Relay " #n, NODE_FG_GRID,            \
		relay##n##_note,                                                                   \
		POLICY("relay" #n "_boot", app_cfg.relay_boot[i], NULL),                           \
		NUM(NODE_FT_UINT, "relay" #n "_auto", "Auto-off (s)", app_cfg.relay_auto_s[i], 0,  \
		    86400, 0, "0 = never", relay_auto_changed))
#define RELAY_FIELDS_N(i, n) RELAY_FIELDS_(i, n)
#define RELAY_FIELDS(i, _)   RELAY_FIELDS_N(i, UTIL_INC(i))

LISTIFY(RELAYS, RELAY_FIELDS, (;));

/* ---- Sensor ---- */

static void interval_changed(const struct node_field *f)
{
	ARG_UNUSED(f);
	climate_set_interval(app_cfg.th_interval_s);
}

static void offset_changed(const struct node_field *f)
{
	ARG_UNUSED(f);
	climate_set_offsets(app_cfg.t_offset, app_cfg.h_offset);
}

static void sensor_note(struct node_html *out)
{
	const char *th = climate_name();
	bool p = climate_has_pressure();

	if (th) {
		node_html_printf(out, "<p>%s%s found.</p>", th, p ? " and BMP280" : "");
	} else if (p) {
		node_html_printf(out, "<p>BMP280 found (pressure only).</p>");
	} else {
		node_html_printf(out, "<p>No sensor found at boot (I2C: SDA GPIO6, SCL GPIO7; SHT3x "
				      "0x44/0x45, AHT20 0x38, BMP280 0x76/0x77).</p>");
	}
}

NODE_FIELDS_DEFINE_NOTE(app_g70_sensor, "Sensor", "Temperature and humidity", NODE_FG_GRID,
			sensor_note,
	NUM(NODE_FT_UINT, "th_interval", "Read every (s)", app_cfg.th_interval_s, TH_INTERVAL_MIN,
	    TH_INTERVAL_MAX, 0, NULL, interval_changed),
	NUM(NODE_FT_INT, "t_offset", "Temperature offset (°C)", app_cfg.t_offset,
	    -TH_T_OFFSET_MAX, TH_T_OFFSET_MAX, NODE_FF_TENTHS,
	    "Added to the reading; a sensor near the board reads warm.", offset_changed),
	NUM(NODE_FT_INT, "h_offset", "Humidity offset (%RH)", app_cfg.h_offset, -TH_H_OFFSET_MAX,
	    TH_H_OFFSET_MAX, NODE_FF_TENTHS, NULL, offset_changed));
