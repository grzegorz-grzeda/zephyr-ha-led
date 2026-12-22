/* SPDX-License-Identifier: Apache-2.0 */
/*
 * Fakes of zled's hardware-bound functions (led.c, relay.c, climate.c, light_json.c) for the
 * declarations under test (src/fields.c, src/ha.c, src/web_app.c). They do nothing; the tests
 * check what the declarations publish and render, not what the handlers do.
 */
#include <errno.h>
#include <string.h>
#include <zephyr/devicetree.h>
#include <zephyr/sys/util.h>

#include "app.h"
#include "stubs.h"

bool zled_test_climate_present;
const char *zled_test_climate_name;
bool zled_test_pressure;

bool climate_present(void)
{
	return zled_test_climate_present;
}

const char *climate_name(void)
{
	if (!zled_test_climate_present) {
		return NULL;
	}
	return zled_test_climate_name ? zled_test_climate_name : "SHT3x";
}

bool climate_has_pressure(void)
{
	return zled_test_pressure;
}

struct climate climate_get(void)
{
	return (struct climate){0};
}

int climate_set_interval(uint16_t s)
{
	ARG_UNUSED(s);
	return 0;
}

int climate_set_offsets(int16_t t, int16_t h)
{
	ARG_UNUSED(t);
	ARG_UNUSED(h);
	return 0;
}

/* led.c:61-66: the effect list is part of the light's Discovery (effect_list). */
static const char *const fx_names[] = {
	"None", "Rainbow", "Breathe", "Chase", "Fire", "Candle", "Strobe", "Twinkle",
	"Comet", "Theater", "Scanner", "Wipe", "Meteor rain", "Color cycle", "Aurora",
	"Gradient", "Lava", "Sunrise", "Sunset", "Police", "Sparkle", "Heartbeat",
	"Progress",
};

int led_effect_count(void)
{
	return ARRAY_SIZE(fx_names);
}

const char *led_effect_name(int idx)
{
	return idx >= 0 && idx < (int)ARRAY_SIZE(fx_names) ? fx_names[idx] : fx_names[0];
}

int led_effect_find(const char *name)
{
	for (size_t i = 0; i < ARRAY_SIZE(fx_names); i++) {
		if (!strcmp(name, fx_names[i])) {
			return (int)i;
		}
	}
	return -ENOENT;
}

/* led.c:52 */
static const uint8_t pins[] = {8, 22, 0, 1, 2, 3, 10, 11, 23};

const uint8_t *led_pins(size_t *count)
{
	*count = ARRAY_SIZE(pins);
	return pins;
}

bool led_pin_valid(int pin)
{
	for (size_t i = 0; i < ARRAY_SIZE(pins); i++) {
		if (pins[i] == pin) {
			return true;
		}
	}
	return false;
}

struct led_state led_get(void)
{
	return (struct led_state){0};
}

int led_set(const struct led_state *s)
{
	ARG_UNUSED(s);
	return 0;
}

int led_identify(void)
{
	return 0;
}

int led_set_max_pct(uint8_t pct)
{
	ARG_UNUSED(pct);
	return 0;
}

int led_set_pin(uint8_t pin)
{
	ARG_UNUSED(pin);
	return 0;
}

int led_set_count(uint16_t n)
{
	ARG_UNUSED(n);
	return 0;
}

int led_set_default_fade(uint16_t ms)
{
	ARG_UNUSED(ms);
	return 0;
}

int led_set_speed(uint16_t pct)
{
	ARG_UNUSED(pct);
	return 0;
}

int led_set_reverse(bool reverse)
{
	ARG_UNUSED(reverse);
	return 0;
}

int led_set_boot(uint8_t policy)
{
	ARG_UNUSED(policy);
	return 0;
}

#define USER_NODE DT_PATH(zephyr_user)

int relay_count(void)
{
	return DT_PROP_LEN(USER_NODE, relay_gpios);
}

bool relay_get(int idx)
{
	ARG_UNUSED(idx);
	return false;
}

int relay_set(int idx, bool on)
{
	ARG_UNUSED(idx);
	ARG_UNUSED(on);
	return 0;
}

int relay_set_auto(int idx, uint32_t seconds)
{
	ARG_UNUSED(idx);
	ARG_UNUSED(seconds);
	return 0;
}

int light_json_apply(char *buf, size_t len, const char **err)
{
	ARG_UNUSED(buf);
	ARG_UNUSED(len);
	if (err) {
		*err = NULL;
	}
	return 0;
}

int light_json_state(char *buf, size_t size)
{
	return size ? (buf[0] = '\0', 0) : -ENOSPC;
}
