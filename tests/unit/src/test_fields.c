/* SPDX-License-Identifier: Apache-2.0 */
/*
 * ISSUE-0009: zled's settings as Field descriptors keep the keys, defaults, limits, stored
 * formats and load behaviour of zled v0.20.1 (config.c app_set, Kconfig defaults, web.c
 * limits), and NODE_FF_SMP_WRITABLE is set on exactly the keys smp_hooks.c allowed (all of
 * zled's own keys: smp_hooks.c:31-42). Checked through node_field_find(), node_field_parse()
 * and node_field_format().
 */
#include <errno.h>
#include <string.h>
#include <stdio.h>
#include <zephyr/settings/settings.h>
#include <zephyr/sys/iterable_sections.h>
#include <zephyr/ztest.h>
#include <node/config.h>

#define RELAYS 4 /* boards/...overlay relay-gpios; tests/unit/boards/native_sim*.overlay */

/* Expected values: zled config.c:11-27 + Kconfig (defaults), config.c:65-149 (load clamps),
 * web.c:319-366 (page limits), app.h:10-19. */
static const struct want {
	const char *key;
	const char *def; /* stored text of the default */
	uint8_t type;
	int32_t min, max;
	const char *tab;
} want[] = {
	{"max_bri", "100", NODE_FT_UINT, 1, 100, "Light"},
	{"led_count", "1", NODE_FT_UINT, 1, 300, "Light"},
	{"fade_ms", "500", NODE_FT_UINT, 0, 60000, "Light"},
	{"fx_speed", "100", NODE_FT_UINT, 10, 400, "Light"},
	{"fx_reverse", "0", NODE_FT_BOOL, 0, 1, "Light"},
	{"led_boot", "last", NODE_FT_ENUM, 0, 2, "Light"},
	{"relay1_boot", "off", NODE_FT_ENUM, 0, 2, "Relays"},
	{"relay1_auto", "0", NODE_FT_UINT, 0, 86400, "Relays"},
	{"relay2_boot", "off", NODE_FT_ENUM, 0, 2, "Relays"},
	{"relay2_auto", "0", NODE_FT_UINT, 0, 86400, "Relays"},
	{"relay3_boot", "off", NODE_FT_ENUM, 0, 2, "Relays"},
	{"relay3_auto", "0", NODE_FT_UINT, 0, 86400, "Relays"},
	{"relay4_boot", "off", NODE_FT_ENUM, 0, 2, "Relays"},
	{"relay4_auto", "0", NODE_FT_UINT, 0, 86400, "Relays"},
	{"th_interval", "30", NODE_FT_UINT, 10, 3600, "Sensor"},
	{"t_offset", "0", NODE_FT_INT, -100, 100, "Sensor"},
	{"h_offset", "0", NODE_FT_INT, -200, 200, "Sensor"},
};

/* led_pin: one of led.c:52's pins, default 8 (Kconfig APP_LED_PIN); type is the app's choice */
static const char *const led_pins[] = {"8", "22", "0", "1", "2", "3", "10", "11", "23"};

static const struct node_field *field(const char *key)
{
	const struct node_field *f = node_field_find(key);

	zassert_not_null(f, "no Field app/%s", key);
	return f;
}

static const char *text(const struct node_field *f)
{
	static char buf[NODE_FIELD_STR_MAX];

	zassert_true(node_field_format(f, buf, sizeof(buf)) >= 0, "format %s", f->key);
	return buf;
}

/* Parses (strict: set path, else load path) and returns the stored text; restores after. */
static int parse_then(const char *key, const char *in, bool strict, char *out, size_t len)
{
	const struct node_field *f = field(key);
	char saved[NODE_FIELD_STR_MAX];
	int rc;

	strcpy(saved, text(f));
	rc = node_field_parse(f, in, strict);
	strncpy(out, text(f), len - 1);
	out[len - 1] = '\0';
	zassert_ok(node_field_parse(f, saved, true), "restore %s", key);
	return rc;
}

static const struct node_field_group *group_of(const struct node_field *f)
{
	STRUCT_SECTION_FOREACH(node_field_group, g) {
		if (f >= g->fields && f < g->fields + g->count) {
			return g;
		}
	}
	return NULL;
}

ZTEST(zled_fields, test_zled_keys_exist_with_zled_defaults)
{
	for (size_t i = 0; i < ARRAY_SIZE(want); i++) {
		zassert_str_equal(text(field(want[i].key)), want[i].def, "default of %s",
				  want[i].key);
	}
	zassert_str_equal(text(field("led_pin")), "8", "default of led_pin");
}

ZTEST(zled_fields, test_zled_fields_have_zled_types_and_limits)
{
	for (size_t i = 0; i < ARRAY_SIZE(want); i++) {
		const struct node_field *f = field(want[i].key);

		zassert_equal(f->type, want[i].type, "type of %s", f->key);
		zassert_equal(f->min, want[i].min, "min of %s: %d", f->key, f->min);
		zassert_equal(f->max, want[i].max, "max of %s: %d", f->key, f->max);
	}
	/* offsets are tenths (°C, %RH), stored raw as climate.c:108-114 wrote them */
	zassert_true(field("t_offset")->flags & NODE_FF_TENTHS);
	zassert_true(field("h_offset")->flags & NODE_FF_TENTHS);
}

ZTEST(zled_fields, test_boot_policies_are_off_on_last)
{
	static const char *const keys[] = {"led_boot", "relay1_boot", "relay2_boot",
					   "relay3_boot", "relay4_boot"};

	for (size_t i = 0; i < ARRAY_SIZE(keys); i++) {
		const struct node_field *f = field(keys[i]);

		zassert_equal(f->n_choices, 3, "%s", keys[i]);
		/* policy.c:9: the stored text and the order HA's select shows */
		zassert_str_equal(f->choices[0], "off");
		zassert_str_equal(f->choices[1], "on");
		zassert_str_equal(f->choices[2], "last");
	}
}

ZTEST(zled_fields, test_all_zled_keys_are_smp_writable_like_smp_hooks_allowlist)
{
	for (size_t i = 0; i < ARRAY_SIZE(want); i++) {
		zassert_true(field(want[i].key)->flags & NODE_FF_SMP_WRITABLE,
			     "app/%s was writable over SMP", want[i].key);
	}
	zassert_true(field("led_pin")->flags & NODE_FF_SMP_WRITABLE, "app/led_pin");
}

ZTEST(zled_fields, test_relay_keys_follow_the_devicetree_relay_count)
{
	/* zled stored relay<n>_* for n = 1..relay_count(); the 4 relays of the board */
	zassert_not_null(node_field_find("relay4_boot"), "%d relays", RELAYS);
	zassert_not_null(node_field_find("relay4_auto"), "%d relays", RELAYS);
	zassert_is_null(node_field_find("relay5_boot"), "only %d relays", RELAYS);
	zassert_is_null(node_field_find("relay5_auto"), "only %d relays", RELAYS);
	zassert_is_null(node_field_find("relay0_boot"));
}

ZTEST(zled_fields, test_led_pin_takes_only_zled_data_pins)
{
	char out[NODE_FIELD_STR_MAX];

	for (size_t i = 0; i < ARRAY_SIZE(led_pins); i++) {
		zassert_ok(parse_then("led_pin", led_pins[i], true, out, sizeof(out)), "GPIO%s",
			   led_pins[i]);
		zassert_str_equal(out, led_pins[i], "stored as the GPIO number");
	}
	/* strapping, JTAG, USB pins: smp_hooks.c:55 "not a LED data pin" */
	zassert_not_ok(parse_then("led_pin", "9", true, out, sizeof(out)));
	zassert_not_ok(parse_then("led_pin", "4", true, out, sizeof(out)));
	/* config.c:79-86: a stored pin not in the list is ignored on load */
	zassert_not_ok(parse_then("led_pin", "9", false, out, sizeof(out)));
	zassert_str_equal(out, "8", "kept the previous pin");
}

ZTEST(zled_fields, test_stored_formats_stay_zleds)
{
	char out[NODE_FIELD_STR_MAX];

	/* led.c:432 fx_reverse "1"/"0"; config.c:95-100 */
	zassert_ok(parse_then("fx_reverse", "1", true, out, sizeof(out)));
	zassert_str_equal(out, "1");
	/* policy names, config.c:128-133 */
	zassert_ok(parse_then("relay2_boot", "last", true, out, sizeof(out)));
	zassert_str_equal(out, "last");
	/* offsets in tenths as an integer, climate.c:108-114 */
	zassert_ok(parse_then("t_offset", "-15", true, out, sizeof(out)));
	zassert_str_equal(out, "-15");
	zassert_ok(parse_then("relay3_auto", "300", true, out, sizeof(out)));
	zassert_str_equal(out, "300");
}

ZTEST(zled_fields, test_load_clamps_out_of_range_values_like_zled_config)
{
	static const struct {
		const char *key, *in, *out;
	} v[] = {
		/* config.c:65-71 CLAMP 1..100 */
		{"max_bri", "0", "1"},
		{"max_bri", "150", "100"},
		/* :72-78 CLAMP 1..LED_COUNT_MAX */
		{"led_count", "0", "1"},
		{"led_count", "500", "300"},
		/* :87-94 CLAMP LED_SPEED_MIN..MAX */
		{"fx_speed", "5", "10"},
		{"fx_speed", "999", "400"},
		/* :102-109 CLAMP TH_INTERVAL_MIN..MAX */
		{"th_interval", "5", "10"},
		{"th_interval", "4000", "3600"},
		/* :110-120 CLAMP -max..max */
		{"t_offset", "-500", "-100"},
		{"h_offset", "300", "200"},
		/* :121-127 MIN(60000) */
		{"fade_ms", "65000", "60000"},
		/* :145-147 MIN(86400) */
		{"relay1_auto", "90000", "86400"},
	};
	char out[NODE_FIELD_STR_MAX];

	for (size_t i = 0; i < ARRAY_SIZE(v); i++) {
		parse_then(v[i].key, v[i].in, false, out, sizeof(out));
		zassert_str_equal(out, v[i].out, "load %s=%s", v[i].key, v[i].in);
	}
}

ZTEST(zled_fields, test_load_keeps_previous_policy_on_an_unknown_name)
{
	char out[NODE_FIELD_STR_MAX];

	/* config.c:128-133, :141-144 */
	zassert_not_ok(parse_then("led_boot", "maybe", false, out, sizeof(out)));
	zassert_str_equal(out, "last");
	zassert_not_ok(parse_then("relay1_boot", "maybe", false, out, sizeof(out)));
	zassert_str_equal(out, "off");
}

ZTEST(zled_fields, test_set_rejects_values_outside_zled_page_limits)
{
	char out[NODE_FIELD_STR_MAX];

	/* web.c form_num_ok limits: the set path refuses, nothing changes */
	zassert_equal(parse_then("max_bri", "0", true, out, sizeof(out)), -ERANGE);
	zassert_str_equal(out, "100");
	zassert_equal(parse_then("relay4_auto", "86401", true, out, sizeof(out)), -ERANGE);
	zassert_equal(parse_then("h_offset", "201", true, out, sizeof(out)), -ERANGE);
}

ZTEST(zled_fields, test_zled_fields_sit_on_zled_tabs)
{
	for (size_t i = 0; i < ARRAY_SIZE(want); i++) {
		const struct node_field_group *g = group_of(field(want[i].key));

		zassert_not_null(g, "%s in no group", want[i].key);
		zassert_not_null(g->tab, "%s not on the page", want[i].key);
		zassert_str_equal(g->tab, want[i].tab, "tab of %s", want[i].key);
	}
	zassert_str_equal(group_of(field("led_pin"))->tab, "Light");
}

/*
 * The real load path: settings_runtime_set("app/<key>") feeds the module's "app" handler the
 * stored bytes (no NUL), as settings_load() does at boot. prev is set first (strict), so "kept"
 * is told apart from "reset to the default"; the Field is restored after.
 */
static int load(const char *key, const char *prev, const char *stored, char *out, size_t len)
{
	const struct node_field *f = field(key);
	char saved[NODE_FIELD_STR_MAX], name[24];
	int rc;

	strcpy(saved, text(f));
	zassert_ok(node_field_parse(f, prev, true), "prev %s=%s", key, prev);
	snprintf(name, sizeof(name), "app/%s", key);
	rc = settings_runtime_set(name, stored, strlen(stored));
	strncpy(out, text(f), len - 1);
	out[len - 1] = '\0';
	zassert_ok(node_field_parse(f, saved, true), "restore %s", key);
	return rc;
}

/*
 * Legacy stored text zled's strtoul()/strtol() took (config.c:52-149) that the module's load
 * rules refuse: plain decimal only (node_config.c parse_num), so the Field keeps its value.
 * zled read "100 " as 100, " 5" as 5, "5abc" as 5, "1.5" offsets as 1, "" as 0.
 */
ZTEST(zled_fields, test_load_refuses_legacy_text_and_keeps_the_value)
{
	static const struct {
		const char *key, *prev, *stored;
	} v[] = {
		{"max_bri", "80", "100 "},
		{"max_bri", "80", " 5"},
		{"led_count", "60", "5abc"},
		{"fx_speed", "150", ""},
		{"fade_ms", "1000", "+5"},
		{"relay1_auto", "300", "-5"},     /* no sign on unsigned Fields */
		{"th_interval", "60", "0x10"},
		{"t_offset", "-15", "1.5"},       /* stored tenths are integers, no decimal point */
		{"t_offset", "-15", "-1.5"},
		{"h_offset", "25", ""},
		{"h_offset", "25", "--5"},
	};
	char out[NODE_FIELD_STR_MAX];

	for (size_t i = 0; i < ARRAY_SIZE(v); i++) {
		zassert_not_ok(load(v[i].key, v[i].prev, v[i].stored, out, sizeof(out)),
			       "app/%s=\"%s\" accepted", v[i].key, v[i].stored);
		zassert_str_equal(out, v[i].prev, "app/%s=\"%s\" changed the value", v[i].key,
				  v[i].stored);
	}
}

/*
 * Values of 8 or more characters: zled refused them whole (config.c:39-41, buffer port[8], -ENOMEM:
 * default kept). The module reads up to NODE_FIELD_STR_MAX - 1 bytes and applies its load
 * rules: leading zeros parse, out of range clamps to the Field's limits.
 */
ZTEST(zled_fields, test_load_of_long_values_parses_and_clamps)
{
	static const struct {
		const char *key, *prev, *stored, *want;
	} v[] = {
		{"max_bri", "80", "00000100", "100"},
		{"max_bri", "80", "123456789", "100"},
		{"led_count", "60", "999999999", "300"},
		{"fade_ms", "1000", "0000000250", "250"},
		/* past uint32: clamped, not wrapped */
		{"relay2_auto", "300", "4294967296", "86400"},
		{"th_interval", "60", "00000000005", "10"},
		{"t_offset", "-15", "-99999999", "-100"},
		{"h_offset", "25", "-00000025", "-25"},
	};
	char out[NODE_FIELD_STR_MAX];

	for (size_t i = 0; i < ARRAY_SIZE(v); i++) {
		zassert_ok(load(v[i].key, v[i].prev, v[i].stored, out, sizeof(out)), "app/%s=%s",
			   v[i].key, v[i].stored);
		zassert_str_equal(out, v[i].want, "app/%s=%s", v[i].key, v[i].stored);
	}
}

/* A stored value of NODE_FIELD_STR_MAX bytes or more is refused, the value kept. */
ZTEST(zled_fields, test_load_of_an_oversized_value_keeps_the_value)
{
	char big[NODE_FIELD_STR_MAX + 1], out[NODE_FIELD_STR_MAX];

	memset(big, '1', sizeof(big) - 1);
	big[sizeof(big) - 1] = '\0';
	zassert_not_ok(load("led_count", "60", big, out, sizeof(out)));
	zassert_str_equal(out, "60");
}

/* fx_reverse: zled took '1' as on and anything else as off (config.c:95-100); so does the
 * module's load path (node_config.c parse_bool). */
ZTEST(zled_fields, test_load_of_fx_reverse_is_on_only_for_a_leading_one)
{
	char out[NODE_FIELD_STR_MAX];

	zassert_ok(load("fx_reverse", "1", "yes", out, sizeof(out)));
	zassert_str_equal(out, "0");
	zassert_ok(load("fx_reverse", "0", "1x", out, sizeof(out)));
	zassert_str_equal(out, "1");
}

ZTEST_SUITE(zled_fields, NULL, NULL, NULL, NULL, NULL);
