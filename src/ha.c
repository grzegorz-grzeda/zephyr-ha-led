/* SPDX-License-Identifier: Apache-2.0 */
/*
 * zled's Home Assistant entities and topics on the Node core (<node/mqtt.h>); <base> is
 * "<topic prefix>/<Device ID>". The core adds the Firmware update entity, Restart, the
 * diagnostic sensors, <base>/status, /diag, /version, /restart and /update/install.
 *
 *   <base>/state            {"state":"ON","brightness":..,"color":{..},..} (retained)
 *   <base>/set              commands from HA, same JSON (light_json.c), "progress" too
 *   <base>/progress/set     0-100 from HA's Progress slider: the Progress effect
 *   <base>/relay/<n>/state  ON/OFF (retained); <base>/relay/<n>/set ON/OFF from HA
 *   <base>/relay/<n>/auto   auto-off seconds, 0 = never (retained); .../auto/set from HA
 *   <base>/fx/speed         effect speed in % (retained), .../fx/speed/set from HA
 *   <base>/fx/reverse       ON/OFF effects run backwards (retained), .../set from HA
 *   <base>/boot             light at power-on: off, on or last (retained), .../set from HA
 *   <base>/max              output cap in % (retained), .../set from HA
 *   <base>/identify         PRESS from HA: blink white for 2 s
 *   <base>/climate          {"temperature":21.4,"humidity":45.2,"pressure":1013.2} (retained),
 *                           the readings there are (SHT3x/AHT20, BMP280)
 *
 * Settings from HA go through node_config_set(): stored, then applied by the Field's hook.
 * No kernel or driver calls of its own: tests/unit builds it.
 */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zephyr/devicetree.h>
#include <zephyr/logging/log.h>
#include <zephyr/sys/util.h>
#include <node/config.h>
#include <node/mqtt.h>

#include "app.h"
#include "progress.h"

LOG_MODULE_REGISTER(ha, LOG_LEVEL_INF);

#define RELAYS DT_PROP_LEN_OR(DT_PATH(zephyr_user), relay_gpios, 0)

/* ---- Discovery ---- */

#define RELAY_ENTITIES_(n)                                                                         \
	NODE_ENTITY_DEFINE(a10_relay##n, .component = "switch", .suffix = "relay" #n,             \
			   .name = "Relay " #n, .cmd = "relay/" #n "/set",                         \
			   .state = "relay/" #n "/state");                                         \
	NODE_ENTITY_DEFINE(a11_relay##n##_auto, .component = "number",                             \
			   .suffix = "relay" #n "_auto", .name = "Relay " #n " auto-off",          \
			   .extra = "\"entity_category\":\"config\",\"icon\":\"mdi:timer-outline\","\
				    "\"min\":0,\"max\":86400,\"step\":1,\"mode\":\"box\","         \
				    "\"unit_of_measurement\":\"s\",\"device_class\":\"duration\"", \
			   .cmd = "relay/" #n "/auto/set", .state = "relay/" #n "/auto")
#define RELAY_ENTITIES_N(n)   RELAY_ENTITIES_(n)
#define RELAY_ENTITIES(i, _) RELAY_ENTITIES_N(UTIL_INC(i))

LISTIFY(RELAYS, RELAY_ENTITIES, (;));

NODE_ENTITY_DEFINE(a20_fx_speed, .component = "number", .suffix = "fx_speed",
		   .name = "Effect speed",
		   .extra = "\"entity_category\":\"config\",\"icon\":\"mdi:speedometer\","
			    "\"min\":10,\"max\":400,\"step\":5,\"unit_of_measurement\":\"%\"",
		   .cmd = "fx/speed/set", .state = "fx/speed");
NODE_ENTITY_DEFINE(a21_fx_reverse, .component = "switch", .suffix = "fx_reverse",
		   .name = "Effect reverse",
		   .extra = "\"entity_category\":\"config\",\"icon\":\"mdi:swap-horizontal\"",
		   .cmd = "fx/reverse/set", .state = "fx/reverse");
NODE_ENTITY_DEFINE(a22_progress, .component = "number", .suffix = "progress", .name = "Progress",
		   .extra = "\"icon\":\"mdi:progress-helper\",\"mode\":\"slider\",\"min\":0,"
			    "\"max\":100,\"step\":1,\"unit_of_measurement\":\"%\"",
		   .cmd = "progress/set", .state = "state",
		   .value_template = "{{ value_json.progress }}");
NODE_ENTITY_DEFINE(a23_boot, .component = "select", .suffix = "boot", .name = "Power-on behavior",
		   .extra = "\"entity_category\":\"config\",\"icon\":\"mdi:power-settings\","
			    "\"options\":[\"off\",\"on\",\"last\"]",
		   .cmd = "boot/set", .state = "boot");
NODE_ENTITY_DEFINE(a24_max, .component = "number", .suffix = "max", .name = "Maximum output",
		   .extra = "\"entity_category\":\"config\",\"icon\":\"mdi:brightness-percent\","
			    "\"min\":1,\"max\":100,\"step\":1,\"unit_of_measurement\":\"%\"",
		   .cmd = "max/set", .state = "max");
NODE_ENTITY_DEFINE(a25_identify, .component = "button", .suffix = "identify", .name = "Identify",
		   .extra = "\"entity_category\":\"config\",\"device_class\":\"identify\"",
		   .cmd = "identify");

/* The light: JSON schema with the effect list, and the full device block. */
static int light_disc(struct node_mqtt_disc *d)
{
	const char *base = node_mqtt_disc_base(d);
	size_t n = snprintf(d->buf, d->len,
			    "{\"name\":null,\"unique_id\":\"%s\",\"schema\":\"json\","
			    "\"command_topic\":\"%s/set\",\"state_topic\":\"%s/state\","
			    "\"availability_topic\":\"%s/status\",\"brightness\":true,"
			    "\"supported_color_modes\":[\"rgb\"],\"effect\":true,\"effect_list\":[",
			    node_mqtt_disc_uid(d), base, base, base);

	for (int i = 0; i < led_effect_count() && n < d->len; i++) {
		n += snprintf(d->buf + n, d->len - n, "%s\"%s\"", i ? "," : "", led_effect_name(i));
	}
	if (n < d->len) {
		n += snprintf(d->buf + n, d->len - n, "],\"device\":%s}",
			      node_mqtt_disc_device(d, true));
	}
	if (n >= d->len) {
		return -ENOMEM;
	}
	return node_mqtt_disc_publish(d, "light", NULL, d->buf);
}
NODE_MQTT_DISCOVERY_DEFINE(a00_light, light_disc);

/* Temperature and humidity: only with an SHT3x or AHT20 found at boot; pressure only with a
 * BMP280 (SPEC-0002). */
static const struct node_entity temperature = {
	.component = "sensor", .suffix = "temperature", .name = "Temperature",
	.extra = "\"device_class\":\"temperature\",\"unit_of_measurement\":\"°C\","
		 "\"state_class\":\"measurement\",\"suggested_display_precision\":1",
	.state = "climate", .value_template = "{{ value_json.temperature }}"};
static const struct node_entity humidity = {
	.component = "sensor", .suffix = "humidity", .name = "Humidity",
	.extra = "\"device_class\":\"humidity\",\"unit_of_measurement\":\"%\","
		 "\"state_class\":\"measurement\",\"suggested_display_precision\":1",
	.state = "climate", .value_template = "{{ value_json.humidity }}"};

static const struct node_entity pressure = {
	.component = "sensor", .suffix = "pressure", .name = "Pressure",
	.extra = "\"device_class\":\"atmospheric_pressure\",\"unit_of_measurement\":\"hPa\","
		 "\"state_class\":\"measurement\",\"suggested_display_precision\":1",
	.state = "climate", .value_template = "{{ value_json.pressure }}"};

static int climate_disc(struct node_mqtt_disc *d)
{
	int rc = 0;

	if (climate_present()) {
		rc = node_mqtt_disc_entity(d, &temperature);
		rc = rc ?: node_mqtt_disc_entity(d, &humidity);
	}
	if (climate_has_pressure()) {
		rc = rc ?: node_mqtt_disc_entity(d, &pressure);
	}
	return rc;
}
NODE_MQTT_DISCOVERY_DEFINE(a10_climate, climate_disc);

/* ---- State ---- */

static char out[192];

static int publish_state(void)
{
	light_json_state(out, sizeof(out));
	return node_mqtt_publish("state", out, true);
}
NODE_MQTT_PUBLISHER_DEFINE(ha_pub_state, publish_state);

static int publish_settings(void)
{
	snprintf(out, sizeof(out), "%u", app_cfg.led_speed);
	int rc = node_mqtt_publish("fx/speed", out, true);

	rc = rc ?: node_mqtt_publish("fx/reverse", app_cfg.led_reverse ? "ON" : "OFF", true);
	rc = rc ?: node_mqtt_publish("boot", boot_policy_name(app_cfg.led_boot), true);
	snprintf(out, sizeof(out), "%u", app_cfg.led_max_pct);
	return rc ?: node_mqtt_publish("max", out, true);
}
NODE_MQTT_PUBLISHER_DEFINE(ha_pub_settings, publish_settings);

static int publish_climate(void)
{
	struct climate c = climate_get();

	if (climate_json(out, sizeof(out), &c) <= 0) {
		return 0;
	}
	return node_mqtt_publish("climate", out, true);
}
NODE_MQTT_PUBLISHER_DEFINE(ha_pub_climate, publish_climate);

static int publish_relays(void)
{
	int rc = 0;

	for (int i = 0; rc == 0 && i < relay_count(); i++) {
		char topic[24], val[12];

		snprintf(topic, sizeof(topic), "relay/%d/state", i + 1);
		rc = node_mqtt_publish(topic, relay_get(i) ? "ON" : "OFF", true);
		snprintf(topic, sizeof(topic), "relay/%d/auto", i + 1);
		snprintf(val, sizeof(val), "%u", app_cfg.relay_auto_s[i]);
		rc = rc ?: node_mqtt_publish(topic, val, true);
	}
	return rc;
}
NODE_MQTT_PUBLISHER_DEFINE(ha_pub_relays, publish_relays);

void ha_state_changed(void)
{
	node_mqtt_dirty(&ha_pub_state);
}

void ha_relays_changed(void)
{
	node_mqtt_dirty(&ha_pub_relays);
}

void ha_settings_changed(void)
{
	node_mqtt_dirty(&ha_pub_settings);
}

void ha_climate_changed(void)
{
	node_mqtt_dirty(&ha_pub_climate);
}

/* ---- Commands ---- */

static void light_json(const char *payload, size_t len)
{
	static char buf[256]; /* parsed in place; payloads are at most 255 bytes */
	const char *err;

	memcpy(buf, payload, MIN(len, sizeof(buf) - 1));
	buf[MIN(len, sizeof(buf) - 1)] = '\0';
	if (light_json_apply(buf, strlen(buf), &err)) {
		LOG_WRN("bad command: %s", err ? err : "?");
	}
}

static void on_set(const char *topic, const char *payload, size_t len)
{
	ARG_UNUSED(topic);
	light_json(payload, len);
}
NODE_MQTT_SUB_DEFINE(a00_set, "set", on_set);

/* "relay/<n>/..." -> n - 1, or -1 */
static int relay_index(const char *topic)
{
	int n = topic[6] - '0';

	return topic[7] == '/' && n >= 1 && n <= relay_count() ? n - 1 : -1;
}

static void on_relay(const char *topic, const char *payload, size_t len)
{
	int idx = relay_index(topic);

	ARG_UNUSED(len);
	if (idx < 0) {
		return;
	}
	if (!strcmp(payload, "ON") || !strcmp(payload, "OFF")) {
		relay_set(idx, payload[1] == 'N');
	} else {
		LOG_WRN("relay %d: bad payload", idx + 1);
	}
}
NODE_MQTT_SUB_DEFINE(a01_relay, "relay/+/set", on_relay);

static void on_relay_auto(const char *topic, const char *payload, size_t len)
{
	int idx = relay_index(topic);
	int32_t s;
	char key[16];

	if (idx < 0 || node_mqtt_number(payload, len, &s)) {
		return;
	}
	snprintf(key, sizeof(key), "relay%d_auto", idx + 1);
	app_config_set_num(key, CLAMP(s, 0, 86400));
}
NODE_MQTT_SUB_DEFINE(a02_relay_auto, "relay/+/auto/set", on_relay_auto);

static void on_speed(const char *topic, const char *payload, size_t len)
{
	int32_t pct;

	ARG_UNUSED(topic);
	if (node_mqtt_number(payload, len, &pct) == 0) {
		app_config_set_num("fx_speed", CLAMP(pct, LED_SPEED_MIN, LED_SPEED_MAX));
	}
}
NODE_MQTT_SUB_DEFINE(a03_speed, "fx/speed/set", on_speed);

static void on_reverse(const char *topic, const char *payload, size_t len)
{
	ARG_UNUSED(topic);
	ARG_UNUSED(len);
	if (!strcmp(payload, "ON") || !strcmp(payload, "OFF")) {
		node_config_set("fx_reverse", payload[1] == 'N' ? "1" : "0");
	}
}
NODE_MQTT_SUB_DEFINE(a04_reverse, "fx/reverse/set", on_reverse);

/* "42" or "42.5" from HA's Progress slider: the Progress effect at that value. */
static void on_progress(const char *topic, const char *payload, size_t len)
{
	char cmd[32];
	uint16_t tenths;

	ARG_UNUSED(topic);
	if (progress_parse(payload, len, &tenths)) {
		LOG_WRN("bad progress");
		return;
	}
	snprintf(cmd, sizeof(cmd), "{\"progress\":%u.%u}", tenths / 10, tenths % 10);
	light_json(cmd, strlen(cmd));
}
NODE_MQTT_SUB_DEFINE(a05_progress, "progress/set", on_progress);

static void on_boot(const char *topic, const char *payload, size_t len)
{
	ARG_UNUSED(topic);
	ARG_UNUSED(len);
	if (boot_policy_parse(payload) < 0 || node_config_set("led_boot", payload)) {
		LOG_WRN("bad power-on policy");
	}
}
NODE_MQTT_SUB_DEFINE(a06_boot, "boot/set", on_boot);

static void on_max(const char *topic, const char *payload, size_t len)
{
	int32_t pct;

	ARG_UNUSED(topic);
	if (node_mqtt_number(payload, len, &pct) == 0) {
		app_config_set_num("max_bri", CLAMP(pct, 1, 100));
	}
}
NODE_MQTT_SUB_DEFINE(a07_max, "max/set", on_max);

static void on_identify(const char *topic, const char *payload, size_t len)
{
	ARG_UNUSED(topic);
	ARG_UNUSED(len);
	if (!strcmp(payload, "PRESS")) {
		led_identify();
	}
}
NODE_MQTT_SUB_DEFINE(a08_identify, "identify", on_identify);
