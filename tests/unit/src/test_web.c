/* SPDX-License-Identifier: Apache-2.0 */
/*
 * ISSUE-0009: the Configuration page rendered by the module with zled's Field groups shows
 * zled's tabs as v0.20.1 did, byte for byte (zled_goldens.h: web.c render_form compiled with
 * fixed config): the tab bar, the Device card with Identify (Status tab), and the Light, Relays
 * and Sensor tabs, with the defaults and with values set (ZG "set" variant below).
 */
#include <stdio.h>
#include <string.h>
#include <zephyr/ztest.h>
#include <node/config.h>
#include <node/web.h>

#include "node_web.h"
#include "stubs.h"
#include "zled_goldens.h"

static char page[CONFIG_NODE_WEB_PAGE_MAX];

/* The values of the golden "set" variant (gen: web.c render_form with this app_cfg). */
static const char *const set_values[][2] = {
	{"max_bri", "80"},      {"led_pin", "22"},     {"led_count", "60"},
	{"fade_ms", "1000"},    {"fx_speed", "150"},   {"fx_reverse", "1"},
	{"led_boot", "on"},     {"relay2_boot", "last"}, {"relay3_auto", "300"},
	{"th_interval", "60"},  {"t_offset", "-15"},   {"h_offset", "25"},
};
static char saved[ARRAY_SIZE(set_values)][NODE_FIELD_STR_MAX];
static bool changed;

static const struct node_field *field(const char *key)
{
	const struct node_field *f = node_field_find(key);

	zassert_not_null(f, "no Field app/%s", key);
	return f;
}

static void set_variant(void)
{
	memset(saved, 0, sizeof(saved));
	for (size_t i = 0; i < ARRAY_SIZE(set_values); i++) {
		const struct node_field *f = field(set_values[i][0]);

		zassert_true(node_field_format(f, saved[i], sizeof(saved[i])) >= 0);
		zassert_ok(node_field_parse(f, set_values[i][1], true), "%s", f->key);
	}
	changed = true;
}

static void after(void *fixture)
{
	ARG_UNUSED(fixture);
	zled_test_climate_name = NULL;
	zled_test_pressure = false;
	if (!changed) {
		return;
	}
	for (size_t i = 0; i < ARRAY_SIZE(set_values); i++) {
		const struct node_field *f = node_field_find(set_values[i][0]);

		if (f && saved[i][0]) {
			(void)node_field_parse(f, saved[i], true);
		}
	}
	changed = false;
}

static const char *render(bool climate)
{
	struct node_html out;
	const struct node_web_page_ctx ctx = {
		.device_id = ZG_ID,
		.fw_version = ZG_VERSION,
		.ssid = "",
		.diag_json = "{}",
		.csrf = "0123456789abcdef0123456789abcdef",
	};

	zled_test_climate_present = climate;
	node_html_init(&out, page, sizeof(page));
	node_web_render_page(&out, &ctx);
	zassert_false(out.overflow, "page does not fit");
	return page;
}

/* The content of tab section idx (between its <section> and the next "</section>"). */
static const char *section(const char *p, int idx)
{
	static char sec[CONFIG_NODE_WEB_PAGE_MAX];
	char open[40];
	const char *s, *e;

	snprintf(open, sizeof(open), "<section id=p%d data-t=%d>", idx, idx);
	s = strstr(p, open);
	zassert_not_null(s, "no tab %d", idx);
	s += strlen(open);
	e = strstr(s, "</section>");
	zassert_not_null(e);
	memcpy(sec, s, e - s);
	sec[e - s] = '\0';
	return sec;
}

/* zled's tab order: Status, Wi-Fi, MQTT, Light, Relays, Sensor, Time, Firmware, Access */
enum { TAB_STATUS = 0, TAB_LIGHT = 3, TAB_RELAYS = 4, TAB_SENSOR = 5 };

ZTEST(zled_web, test_tab_bar_is_zleds)
{
	zassert_not_null(strstr(render(false), zg_nav), "tab bar differs from zled's");
}

ZTEST(zled_web, test_status_tab_has_zleds_identify_card)
{
	zassert_not_null(strstr(section(render(false), TAB_STATUS), zg_status_card),
			 "Device card differs from zled's");
}

ZTEST(zled_web, test_light_tab_matches_zled_with_defaults)
{
	zassert_str_equal(section(render(false), TAB_LIGHT), zg_tab_light_def);
}

ZTEST(zled_web, test_relays_tab_matches_zled_with_defaults)
{
	zassert_str_equal(section(render(false), TAB_RELAYS), zg_tab_relays_def);
}

ZTEST(zled_web, test_sensor_tab_matches_zled_without_a_sensor)
{
	zassert_str_equal(section(render(false), TAB_SENSOR), zg_tab_sensor_def);
}

ZTEST(zled_web, test_light_tab_matches_zled_with_values_set)
{
	set_variant();
	zassert_str_equal(section(render(true), TAB_LIGHT), zg_tab_light_set);
}

ZTEST(zled_web, test_relays_tab_matches_zled_with_values_set)
{
	set_variant();
	zassert_str_equal(section(render(true), TAB_RELAYS), zg_tab_relays_set);
}

ZTEST(zled_web, test_sensor_tab_matches_zled_with_a_sensor_and_offsets)
{
	set_variant();
	zassert_str_equal(section(render(true), TAB_SENSOR), zg_tab_sensor_set);
}

/* Each relay card names its output from the devicetree (boards/native_sim.overlay: GPIO18-21). */
ZTEST(zled_web, test_relay_cards_name_their_devicetree_pins)
{
	const char *tab = section(render(false), TAB_RELAYS);
	char want[64];

	for (int n = 1; n <= 4; n++) {
		snprintf(want, sizeof(want), "<h2>Relay %d</h2><p>Output GPIO%d, active high.</p>", n,
			 17 + n);
		zassert_not_null(strstr(tab, want), "%s", want);
	}
}

/* SPEC-0002: the note names the chips found. */
ZTEST(zled_web, test_sensor_tab_names_aht20_and_bmp280)
{
	zled_test_climate_name = "AHT20";
	zled_test_pressure = true;
	zassert_not_null(strstr(section(render(true), TAB_SENSOR), "<p>AHT20 and BMP280 found.</p>"));
}

ZTEST(zled_web, test_sensor_tab_with_a_bmp280_alone)
{
	zled_test_pressure = true;
	zassert_not_null(strstr(section(render(false), TAB_SENSOR),
				"<p>BMP280 found (pressure only).</p>"));
}

ZTEST_SUITE(zled_web, NULL, NULL, NULL, after, NULL);
