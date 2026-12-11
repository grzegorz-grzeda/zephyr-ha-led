/* SPDX-License-Identifier: Apache-2.0 */
/*
 * MQTT client + Home Assistant MQTT discovery (JSON schema light).
 *
 *   <prefix>/<id>/status   online/offline (retained, LWT)
 *   <prefix>/<id>/state    {"state":"ON","brightness":..,"color":{..}} (retained)
 *   <prefix>/<id>/set      commands from HA, same JSON (light_json.c), "progress" too
 *   <prefix>/<id>/progress/set  0-100 from HA's Progress slider: the Progress effect
 *   <prefix>/<id>/relay/<n>/state   ON/OFF (retained), n = 1..4
 *   <prefix>/<id>/relay/<n>/set     ON/OFF from HA
 *   <prefix>/<id>/relay/<n>/auto    auto-off seconds, 0 = never (retained)
 *   <prefix>/<id>/relay/<n>/auto/set  new auto-off from HA
 *   <prefix>/<id>/fx/speed     effect speed in % (retained), .../fx/speed/set from HA
 *   <prefix>/<id>/fx/reverse   ON/OFF effects run backwards (retained), .../set from HA
 *   <prefix>/<id>/boot        light at power-on: off, on or last (retained), .../set from HA
 *   <prefix>/<id>/max         output cap in % (retained), .../set from HA
 *   <prefix>/<id>/identify    PRESS from HA: blink white for 2 s
 *   <prefix>/<id>/climate      {"temperature":21.4,"humidity":45.2} (retained), with an SHT3x
 *   <prefix>/<id>/version  {"installed_version":..,"in_progress":..} (retained)
 *   <prefix>/<id>/update/install  "install" from HA: HTTP FOTA from app/fw_url
 *   <prefix>/latest        latest released version, published by HA (retained)
 *   <prefix>/<id>/restart  PRESS from HA: reboot
 *   <discovery>/light/zled_<id>/config            light discovery (retained)
 *   <prefix>/<id>/diag     {"rssi":..,"ssid":..,"ip":..,"uptime":..,"reset":..,
 *                          "time":..,"synced":..}, on connect, every minute and
 *                          after the first time sync
 *   <discovery>/light/zled_<id>/config            light discovery (retained)
 *   <discovery>/switch/zled_<id>_relay<n>/config  switch discovery (retained)
 *   <discovery>/sensor/zled_<id>_<key>/config     diagnostic sensors (retained)
 *   <discovery>/number/zled_<id>_relay<n>_auto/config  auto-off (retained)
 *   <discovery>/number/zled_<id>_fx_speed/config      effect speed (retained)
 *   <discovery>/switch/zled_<id>_fx_reverse/config    effect direction (retained)
 *   <discovery>/number/zled_<id>_progress/config      progress slider (retained)
 *   <discovery>/select/zled_<id>_boot/config          power-on policy (retained)
 *   <discovery>/number/zled_<id>_max/config           output cap (retained)
 *   <discovery>/button/zled_<id>_identify/config      identify (retained)
 *   <discovery>/sensor/zled_<id>_{temperature,humidity}/config  with an SHT3x (retained)
 *   <discovery>/update/zled_<id>/config           firmware version (retained)
 *   <discovery>/button/zled_<id>_restart/config   restart (retained)
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/net/conn_mgr_monitor.h>
#include <zephyr/net/mqtt.h>
#include <zephyr/net/net_mgmt.h>
#include <zephyr/net/socket.h>
#include <zephyr/random/random.h>
#include <zephyr/sys/reboot.h>
#include <zephyr/app_version.h>
#include <zephyr/task_wdt/task_wdt.h>

#include "app.h"
#include "led_fx.h"
#include "progress.h"

LOG_MODULE_REGISTER(mqtt_ha, LOG_LEVEL_INF);

#define RETRY_DELAY K_SECONDS(5)
#define POLL_MS     1000
#define DIAG_MS     60000
/* Generous: DNS and TCP connect may block for tens of seconds. */
#define WDT_MS      300000
#define RELEASES    "https://github.com/grzegorz-grzeda/zephyr-ha-led/releases"

static struct mqtt_client client;
static uint8_t rx_buf[512];
static uint8_t tx_buf[1536];
static struct net_sockaddr_storage broker;
static struct mqtt_utf8 user, pass, will_msg;
static struct mqtt_topic will_topic;

static char t_base[64], t_status[96], t_state[96], t_set[96], t_config[128], t_diag[96];
static char t_relay_set[96]; /* <base>/relay/+/set */
static char t_relay_auto_set[96]; /* <base>/relay/+/auto/set */
static char t_version[96], t_restart[96], t_install[96];
static char t_climate[96];
static char t_speed[96], t_speed_set[104], t_reverse[96], t_reverse_set[104];
static char t_progress_set[104];
static char t_boot[96], t_boot_set[104], t_max[96], t_max_set[104], t_identify[96];
static int wdt_ch = -1;
static char payload[1152];

static K_SEM_DEFINE(net_up, 0, 1);
static atomic_t online;
static atomic_t state_dirty;
static atomic_t relay_dirty; /* bit per relay */
static atomic_t relay_auto_dirty; /* bit per relay */
static atomic_t settings_dirty;
static atomic_t climate_dirty;
static atomic_t fota_pct = ATOMIC_INIT(-1);
static atomic_t version_dirty;
static atomic_t diag_dirty;
static bool connected, closed;
/* Planned restart (mqtt_ha_going_down): say offline, then stay down. */
static atomic_t going_down;
static atomic_t session_ready;
static K_SEM_DEFINE(down_done, 0, 1);
static k_tid_t mqtt_self;


static struct mqtt_utf8 utf8(const char *s)
{
	return (struct mqtt_utf8){.utf8 = (const uint8_t *)s, .size = strlen(s)};
}

static int publish(const char *topic, const char *msg, bool retain)
{
	struct mqtt_publish_param p = {
		.message.topic = {.topic = utf8(topic), .qos = MQTT_QOS_0_AT_MOST_ONCE},
		.message.payload = {.data = (uint8_t *)msg, .len = strlen(msg)},
		.message_id = sys_rand16_get(),
		.retain_flag = retain,
	};

	return mqtt_publish(&client, &p);
}

/* Offline first: a clean DISCONNECT suppresses the LWT, so HA would not know. */
static void say_offline(void)
{
	publish(t_status, "offline", true);
	mqtt_disconnect(&client, NULL);
	LOG_INF("told the broker: offline");
}

static int publish_state(void)
{
	light_json_state(payload, sizeof(payload));
	return publish(t_state, payload, true);
}

static int publish_discovery(void)
{
	const char *id = app_device_id();
	char effects[320] = "";

	for (int i = 0; i < led_effect_count(); i++) {
		size_t n = strlen(effects);

		snprintf(effects + n, sizeof(effects) - n, "%s\"%s\"", i ? "," : "",
			 led_effect_name(i));
	}

	snprintf(payload, sizeof(payload),
		 "{\"name\":null,\"unique_id\":\"zled_%s\",\"schema\":\"json\","
		 "\"command_topic\":\"%s\",\"state_topic\":\"%s\","
		 "\"availability_topic\":\"%s\",\"brightness\":true,"
		 "\"supported_color_modes\":[\"rgb\"],"
		 "\"effect\":true,\"effect_list\":[%s],"
		 "\"device\":{\"identifiers\":[\"zled_%s\"],\"name\":\"zled %s\","
		 "\"model\":\"nanoESP32-C6\",\"sw_version\":\"%s\"}}",
		 id, t_set, t_state, t_status, effects, id, id, APP_VERSION_STRING);
	return publish(t_config, payload, true);
}

static int publish_relay(int idx)
{
	char topic[112];

	snprintf(topic, sizeof(topic), "%s/relay/%d/state", t_base, idx + 1);
	return publish(topic, relay_get(idx) ? "ON" : "OFF", true);
}

static int publish_relay_discovery(int idx)
{
	const char *id = app_device_id();
	char topic[128];
	int n = idx + 1;

	snprintf(topic, sizeof(topic), "%s/switch/zled_%s_relay%d/config",
		 app_cfg.discovery_prefix, id, n);
	snprintf(payload, sizeof(payload),
		 "{\"name\":\"Relay %d\",\"unique_id\":\"zled_%s_relay%d\","
		 "\"command_topic\":\"%s/relay/%d/set\","
		 "\"state_topic\":\"%s/relay/%d/state\","
		 "\"availability_topic\":\"%s\","
		 "\"device\":{\"identifiers\":[\"zled_%s\"]}}",
		 n, id, n, t_base, n, t_base, n, t_status, id);
	return publish(topic, payload, true);
}

/* Diagnostic sensors: a value from <base>/diag each, in the device's diagnostic list. */
static const struct {
	const char *key, *name, *extra;
} sensors[] = {
	{"rssi", "Wi-Fi signal",
	 "\"device_class\":\"signal_strength\",\"unit_of_measurement\":\"dBm\","
	 "\"state_class\":\"measurement\","},
	{"ssid", "Wi-Fi network", "\"icon\":\"mdi:wifi\","},
	{"ip", "IP address", "\"icon\":\"mdi:ip-network\","},
	{"uptime", "Uptime",
	 "\"device_class\":\"duration\",\"unit_of_measurement\":\"s\","},
	{"reset", "Last reset", "\"icon\":\"mdi:restart\","},
	/* null until the first sync: "None" leaves the sensor unknown */
	{"synced", "Last time sync", "\"device_class\":\"timestamp\","},
};

static int publish_sensor_discovery(int idx)
{
	const char *id = app_device_id();
	char topic[128];

	snprintf(topic, sizeof(topic), "%s/sensor/zled_%s_%s/config", app_cfg.discovery_prefix,
		 id, sensors[idx].key);
	snprintf(payload, sizeof(payload),
		 "{\"name\":\"%s\",\"unique_id\":\"zled_%s_%s\",%s"
		 "\"entity_category\":\"diagnostic\","
		 "\"state_topic\":\"%s\",\"value_template\":\"{{ value_json.%s }}\","
		 "\"availability_topic\":\"%s\","
		 "\"device\":{\"identifiers\":[\"zled_%s\"]}}",
		 sensors[idx].name, id, sensors[idx].key, sensors[idx].extra, t_diag,
		 sensors[idx].key, t_status, id);
	return publish(topic, payload, true);
}

static int publish_diag(void)
{
	diag_json(payload, sizeof(payload));
	return publish(t_diag, payload, false);
}

static int publish_relay_auto(int idx)
{
	char topic[112], val[8];

	snprintf(topic, sizeof(topic), "%s/relay/%d/auto", t_base, idx + 1);
	snprintf(val, sizeof(val), "%u", app_cfg.relay_auto_s[idx]);
	return publish(topic, val, true);
}

static int publish_relay_auto_discovery(int idx)
{
	const char *id = app_device_id();
	char topic[128];
	int n = idx + 1;

	snprintf(topic, sizeof(topic), "%s/number/zled_%s_relay%d_auto/config",
		 app_cfg.discovery_prefix, id, n);
	snprintf(payload, sizeof(payload),
		 "{\"name\":\"Relay %d auto-off\",\"unique_id\":\"zled_%s_relay%d_auto\","
		 "\"entity_category\":\"config\",\"icon\":\"mdi:timer-outline\","
		 "\"min\":0,\"max\":86400,\"step\":1,\"mode\":\"box\","
		 "\"unit_of_measurement\":\"s\",\"device_class\":\"duration\","
		 "\"command_topic\":\"%s/relay/%d/auto/set\","
		 "\"state_topic\":\"%s/relay/%d/auto\","
		 "\"availability_topic\":\"%s\","
		 "\"device\":{\"identifiers\":[\"zled_%s\"]}}",
		 n, id, n, t_base, n, t_base, n, t_status, id);
	return publish(topic, payload, true);
}

static int publish_settings(void)
{
	char val[8];

	snprintf(val, sizeof(val), "%u", app_cfg.led_speed);
	int rc = publish(t_speed, val, true);

	rc = rc ?: publish(t_reverse, app_cfg.led_reverse ? "ON" : "OFF", true);
	rc = rc ?: publish(t_boot, boot_policy_name(app_cfg.led_boot), true);
	snprintf(val, sizeof(val), "%u", app_cfg.led_max_pct);
	return rc ?: publish(t_max, val, true);
}

static int publish_fx_discovery(void)
{
	const char *id = app_device_id();
	char topic[128];

	snprintf(topic, sizeof(topic), "%s/number/zled_%s_fx_speed/config",
		 app_cfg.discovery_prefix, id);
	snprintf(payload, sizeof(payload),
		 "{\"name\":\"Effect speed\",\"unique_id\":\"zled_%s_fx_speed\","
		 "\"entity_category\":\"config\",\"icon\":\"mdi:speedometer\","
		 "\"min\":%d,\"max\":%d,\"step\":5,\"unit_of_measurement\":\"%%\","
		 "\"command_topic\":\"%s\",\"state_topic\":\"%s\","
		 "\"availability_topic\":\"%s\","
		 "\"device\":{\"identifiers\":[\"zled_%s\"]}}",
		 id, LED_SPEED_MIN, LED_SPEED_MAX, t_speed_set, t_speed, t_status, id);
	int rc = publish(topic, payload, true);

	snprintf(topic, sizeof(topic), "%s/switch/zled_%s_fx_reverse/config",
		 app_cfg.discovery_prefix, id);
	snprintf(payload, sizeof(payload),
		 "{\"name\":\"Effect reverse\",\"unique_id\":\"zled_%s_fx_reverse\","
		 "\"entity_category\":\"config\",\"icon\":\"mdi:swap-horizontal\","
		 "\"command_topic\":\"%s\",\"state_topic\":\"%s\","
		 "\"availability_topic\":\"%s\","
		 "\"device\":{\"identifiers\":[\"zled_%s\"]}}",
		 id, t_reverse_set, t_reverse, t_status, id);
	return rc ?: publish(topic, payload, true);
}

/* Power-on policy (select), output cap (number) and Identify (button). */
static int publish_settings_discovery(void)
{
	const char *id = app_device_id();
	char topic[128];

	snprintf(topic, sizeof(topic), "%s/select/zled_%s_boot/config",
		 app_cfg.discovery_prefix, id);
	snprintf(payload, sizeof(payload),
		 "{\"name\":\"Power-on behavior\",\"unique_id\":\"zled_%s_boot\","
		 "\"entity_category\":\"config\",\"icon\":\"mdi:power-settings\","
		 "\"options\":[\"%s\",\"%s\",\"%s\"],"
		 "\"command_topic\":\"%s\",\"state_topic\":\"%s\","
		 "\"availability_topic\":\"%s\","
		 "\"device\":{\"identifiers\":[\"zled_%s\"]}}",
		 id, boot_policy_name(BOOT_OFF), boot_policy_name(BOOT_ON),
		 boot_policy_name(BOOT_LAST), t_boot_set, t_boot, t_status, id);
	int rc = publish(topic, payload, true);

	snprintf(topic, sizeof(topic), "%s/number/zled_%s_max/config",
		 app_cfg.discovery_prefix, id);
	snprintf(payload, sizeof(payload),
		 "{\"name\":\"Maximum output\",\"unique_id\":\"zled_%s_max\","
		 "\"entity_category\":\"config\",\"icon\":\"mdi:brightness-percent\","
		 "\"min\":1,\"max\":100,\"step\":1,\"unit_of_measurement\":\"%%\","
		 "\"command_topic\":\"%s\",\"state_topic\":\"%s\","
		 "\"availability_topic\":\"%s\","
		 "\"device\":{\"identifiers\":[\"zled_%s\"]}}",
		 id, t_max_set, t_max, t_status, id);
	rc = rc ?: publish(topic, payload, true);

	snprintf(topic, sizeof(topic), "%s/button/zled_%s_identify/config",
		 app_cfg.discovery_prefix, id);
	snprintf(payload, sizeof(payload),
		 "{\"name\":\"Identify\",\"unique_id\":\"zled_%s_identify\","
		 "\"entity_category\":\"config\",\"device_class\":\"identify\","
		 "\"command_topic\":\"%s\",\"availability_topic\":\"%s\","
		 "\"device\":{\"identifiers\":[\"zled_%s\"]}}",
		 id, t_identify, t_status, id);
	return rc ?: publish(topic, payload, true);
}

/* Progress: a slider in the device's controls; its value rides in the light's state. */
static int publish_progress_discovery(void)
{
	const char *id = app_device_id();
	char topic[128];

	snprintf(topic, sizeof(topic), "%s/number/zled_%s_progress/config",
		 app_cfg.discovery_prefix, id);
	snprintf(payload, sizeof(payload),
		 "{\"name\":\"Progress\",\"unique_id\":\"zled_%s_progress\","
		 "\"icon\":\"mdi:progress-helper\",\"mode\":\"slider\","
		 "\"min\":0,\"max\":100,\"step\":1,\"unit_of_measurement\":\"%%\","
		 "\"command_topic\":\"%s\",\"state_topic\":\"%s\","
		 "\"value_template\":\"{{ value_json.progress }}\","
		 "\"availability_topic\":\"%s\","
		 "\"device\":{\"identifiers\":[\"zled_%s\"]}}",
		 id, t_progress_set, t_state, t_status, id);
	return publish(topic, payload, true);
}

static int publish_climate(void)
{
	struct climate c = climate_get();
	char t[12], h[12];

	if (!c.ok) {
		return 0;
	}
	climate_format(t, sizeof(t), c.t);
	climate_format(h, sizeof(h), c.h);
	snprintf(payload, sizeof(payload), "{\"temperature\":%s,\"humidity\":%s}", t, h);
	return publish(t_climate, payload, true);
}

static int publish_climate_discovery(void)
{
	static const struct {
		const char *key, *name, *unit;
	} q[] = {
		{"temperature", "Temperature", "°C"},
		{"humidity", "Humidity", "%"},
	};
	const char *id = app_device_id();
	char topic[128];
	int rc = 0;

	if (!climate_present()) {
		return 0;
	}
	for (size_t i = 0; rc == 0 && i < ARRAY_SIZE(q); i++) {
		snprintf(topic, sizeof(topic), "%s/sensor/zled_%s_%s/config",
			 app_cfg.discovery_prefix, id, q[i].key);
		snprintf(payload, sizeof(payload),
			 "{\"name\":\"%s\",\"unique_id\":\"zled_%s_%s\","
			 "\"device_class\":\"%s\",\"unit_of_measurement\":\"%s\","
			 "\"state_class\":\"measurement\",\"suggested_display_precision\":1,"
			 "\"state_topic\":\"%s\",\"value_template\":\"{{ value_json.%s }}\","
			 "\"availability_topic\":\"%s\","
			 "\"device\":{\"identifiers\":[\"zled_%s\"]}}",
			 q[i].name, id, q[i].key, q[i].key, q[i].unit, t_climate, q[i].key, t_status,
			 id);
		rc = publish(topic, payload, true);
	}
	return rc;
}

static int publish_version(void)
{
	int pct = (int)atomic_get(&fota_pct);

	if (pct < 0) {
		snprintf(payload, sizeof(payload),
			 "{\"installed_version\":\"%s\",\"in_progress\":false}",
			 APP_VERSION_STRING);
	} else {
		snprintf(payload, sizeof(payload),
			 "{\"installed_version\":\"%s\",\"in_progress\":true,"
			 "\"update_percentage\":%d}", APP_VERSION_STRING, pct);
	}
	return publish(t_version, payload, true);
}

static int publish_update_discovery(void)
{
	const char *id = app_device_id();
	char topic[128];

	snprintf(topic, sizeof(topic), "%s/update/zled_%s/config", app_cfg.discovery_prefix, id);
	snprintf(payload, sizeof(payload),
		 "{\"name\":\"Firmware\",\"unique_id\":\"zled_%s_fw\","
		 "\"entity_category\":\"diagnostic\",\"device_class\":\"firmware\","
		 "\"state_topic\":\"%s\",\"latest_version_topic\":\"%s/latest\","
		 "\"release_url\":\"" RELEASES "\",\"title\":\"zephyr-ha-led\","
		 "\"command_topic\":\"%s\",\"payload_install\":\"install\","
		 "\"availability_topic\":\"%s\","
		 "\"device\":{\"identifiers\":[\"zled_%s\"]}}",
		 id, t_version, app_cfg.topic_prefix, t_install, t_status, id);
	int rc = publish(topic, payload, true);

	snprintf(topic, sizeof(topic), "%s/button/zled_%s_restart/config",
		 app_cfg.discovery_prefix, id);
	snprintf(payload, sizeof(payload),
		 "{\"name\":\"Restart\",\"unique_id\":\"zled_%s_restart\","
		 "\"entity_category\":\"config\",\"device_class\":\"restart\","
		 "\"command_topic\":\"%s\",\"availability_topic\":\"%s\","
		 "\"device\":{\"identifiers\":[\"zled_%s\"]}}",
		 id, t_restart, t_status, id);
	return rc ?: publish(topic, payload, true);
}

/* <base>/relay/<n><tail> (n = 1..9) → relay index, or -1 */
static int relay_topic_index(const struct mqtt_utf8 *topic, const char *tail)
{
	static const char head[] = "/relay/";
	size_t base_len = strlen(t_base);
	const char *t = (const char *)topic->utf8;

	if (topic->size != base_len + strlen(head) + 1 + strlen(tail) ||
	    memcmp(t, t_base, base_len)) {
		return -1;
	}
	t += base_len;
	if (memcmp(t, head, strlen(head)) || memcmp(t + strlen(head) + 1, tail, strlen(tail))) {
		return -1;
	}
	int n = t[strlen(head)] - '0';

	return n >= 1 && n <= relay_count() ? n - 1 : -1;
}

static void handle_command(char *buf, size_t len)
{
	const char *err;

	if (light_json_apply(buf, len, &err)) {
		LOG_WRN("bad command: %s", err);
	}
}

/* Progress number from HA: "42" or "42.5" → the Progress effect at that value. */
static void handle_progress(const char *buf)
{
	char cmd[32];
	uint16_t tenths;

	if (progress_parse(buf, strlen(buf), &tenths)) {
		LOG_WRN("bad progress");
		return;
	}
	snprintf(cmd, sizeof(cmd), "{\"progress\":%u.%u}", tenths / 10, tenths % 10);
	handle_command(cmd, strlen(cmd));
}

static bool is_topic(const struct mqtt_utf8 *t, const char *want)
{
	return t->size == strlen(want) && !memcmp(t->utf8, want, t->size);
}

/* "42" or "42.0" (HA sends floats) → 0, else -EINVAL */
static int whole_number(const char *buf, unsigned long *out)
{
	char *end;

	*out = strtoul(buf, &end, 10);
	return end != buf && (*end == '\0' || *end == '.') ? 0 : -EINVAL;
}

static void on_publish(struct mqtt_client *c, const struct mqtt_publish_param *p)
{
	static char buf[256];
	uint32_t len = p->message.payload.len;
	bool fits = len < sizeof(buf);
	bool is_set = p->message.topic.topic.size == strlen(t_set) &&
		      !memcmp(p->message.topic.topic.utf8, t_set, strlen(t_set));
	/* Check the topic before reading the payload: both share rx_buf. */
	int relay = is_set ? -1 : relay_topic_index(&p->message.topic.topic, "/set");
	int relay_auto = is_set ? -1 : relay_topic_index(&p->message.topic.topic, "/auto/set");
	bool restart = p->message.topic.topic.size == strlen(t_restart) &&
		       !memcmp(p->message.topic.topic.utf8, t_restart, strlen(t_restart));
	bool install = p->message.topic.topic.size == strlen(t_install) &&
		       !memcmp(p->message.topic.topic.utf8, t_install, strlen(t_install));
	bool speed = p->message.topic.topic.size == strlen(t_speed_set) &&
		     !memcmp(p->message.topic.topic.utf8, t_speed_set, strlen(t_speed_set));
	bool reverse = p->message.topic.topic.size == strlen(t_reverse_set) &&
		       !memcmp(p->message.topic.topic.utf8, t_reverse_set, strlen(t_reverse_set));
	bool progress = p->message.topic.topic.size == strlen(t_progress_set) &&
			!memcmp(p->message.topic.topic.utf8, t_progress_set,
				strlen(t_progress_set));
	bool boot = is_topic(&p->message.topic.topic, t_boot_set);
	bool max = is_topic(&p->message.topic.topic, t_max_set);
	bool identify = is_topic(&p->message.topic.topic, t_identify);

	/* Always drain the payload; keep it only if it fits. */
	for (uint32_t left = len; left > 0;) {
		uint32_t n = MIN(left, sizeof(buf) - 1);

		if (mqtt_readall_publish_payload(c, (uint8_t *)buf, n)) {
			return;
		}
		left -= n;
	}
	if (!fits) {
		return;
	}
	buf[len] = '\0';
	if (is_set) {
		handle_command(buf, len);
	} else if (relay >= 0) {
		if (!strcmp(buf, "ON") || !strcmp(buf, "OFF")) {
			relay_set(relay, buf[1] == 'N');
		} else {
			LOG_WRN("relay %d: bad payload", relay + 1);
		}
	} else if (relay_auto >= 0) {
		char *end;
		unsigned long secs = strtoul(buf, &end, 10);

		/* HA may send "300.0" */
		if (end != buf && (*end == '\0' || *end == '.')) {
			relay_set_auto(relay_auto, secs);
		}
	} else if (speed) {
		char *end;
		unsigned long pct = strtoul(buf, &end, 10);

		/* HA may send "150.0" */
		if (end != buf && (*end == '\0' || *end == '.')) {
			led_set_speed((uint16_t)CLAMP(pct, LED_SPEED_MIN, LED_SPEED_MAX));
		}
	} else if (progress) {
		handle_progress(buf);
	} else if (boot) {
		int pol = boot_policy_parse(buf);

		if (pol < 0 || led_set_boot((uint8_t)pol)) {
			LOG_WRN("bad power-on policy");
		}
	} else if (max) {
		unsigned long pct;

		if (whole_number(buf, &pct) == 0) {
			led_set_max_pct((uint8_t)CLAMP(pct, 1, 100));
		}
	} else if (identify && !strcmp(buf, "PRESS")) {
		struct led_state white = {.brightness = 255, .r = 255, .g = 255, .b = 255};

		LOG_INF("identify");
		led_flash(&white, FX_FLASH_SHORT_MS);
	} else if (reverse) {
		if (!strcmp(buf, "ON") || !strcmp(buf, "OFF")) {
			led_set_reverse(buf[1] == 'N');
		}
	} else if (install && !strcmp(buf, "install")) {
		LOG_INF("install requested over MQTT");
		if (fota_start(NULL)) {
			LOG_WRN("FOTA already running");
		}
	} else if (restart && !strcmp(buf, "PRESS")) {
		app_reboot("requested over MQTT");
	}
}

static void mqtt_evt(struct mqtt_client *c, const struct mqtt_evt *evt)
{
	switch (evt->type) {
	case MQTT_EVT_CONNACK:
		if (evt->result == 0) {
			connected = true;
		} else {
			LOG_WRN("broker refused: %d", evt->result);
			closed = true;
		}
		break;
	case MQTT_EVT_DISCONNECT:
		closed = true;
		break;
	case MQTT_EVT_PUBLISH:
		on_publish(c, &evt->param.publish);
		break;
	default:
		break;
	}
}

static int resolve(void)
{
	struct zsock_addrinfo hints = {.ai_family = NET_AF_INET, .ai_socktype = NET_SOCK_STREAM};
	struct zsock_addrinfo *res;
	char port[6];

	snprintf(port, sizeof(port), "%u", app_cfg.mqtt_port);
	int rc = zsock_getaddrinfo(app_cfg.mqtt_host, port, &hints, &res);

	if (rc) {
		LOG_WRN("can't resolve %s: %d", app_cfg.mqtt_host, rc);
		return -EHOSTUNREACH;
	}
	memcpy(&broker, res->ai_addr, MIN(res->ai_addrlen, sizeof(broker)));
	zsock_freeaddrinfo(res);
	return 0;
}

static int connect_broker(void)
{
	static char client_id[32];

	snprintf(client_id, sizeof(client_id), "zled-%s", app_device_id());
	mqtt_client_init(&client);
	client.broker = &broker;
	client.evt_cb = mqtt_evt;
	client.client_id = utf8(client_id);
	client.protocol_version = MQTT_VERSION_3_1_1;
	client.transport.type = MQTT_TRANSPORT_NON_SECURE;
	client.rx_buf = rx_buf;
	client.rx_buf_size = sizeof(rx_buf);
	client.tx_buf = tx_buf;
	client.tx_buf_size = sizeof(tx_buf);
	client.clean_session = 1;
	if (app_cfg.mqtt_user[0]) {
		user = utf8(app_cfg.mqtt_user);
		client.user_name = &user;
	}
	if (app_cfg.mqtt_pass[0]) {
		pass = utf8(app_cfg.mqtt_pass);
		client.password = &pass;
	}
	will_topic = (struct mqtt_topic){.topic = utf8(t_status), .qos = MQTT_QOS_0_AT_MOST_ONCE};
	will_msg = utf8("offline");
	client.will_topic = &will_topic;
	client.will_message = &will_msg;
	client.will_retain = 1;

	connected = false;
	closed = false;
	return mqtt_connect(&client);
}

static int on_connected(void)
{
	struct mqtt_topic subs[] = {
		{.topic = utf8(t_set), .qos = MQTT_QOS_0_AT_MOST_ONCE},
		{.topic = utf8(t_relay_set), .qos = MQTT_QOS_0_AT_MOST_ONCE},
		{.topic = utf8(t_relay_auto_set), .qos = MQTT_QOS_0_AT_MOST_ONCE},
		{.topic = utf8(t_restart), .qos = MQTT_QOS_0_AT_MOST_ONCE},
		{.topic = utf8(t_install), .qos = MQTT_QOS_0_AT_MOST_ONCE},
		{.topic = utf8(t_speed_set), .qos = MQTT_QOS_0_AT_MOST_ONCE},
		{.topic = utf8(t_reverse_set), .qos = MQTT_QOS_0_AT_MOST_ONCE},
		{.topic = utf8(t_progress_set), .qos = MQTT_QOS_0_AT_MOST_ONCE},
		{.topic = utf8(t_boot_set), .qos = MQTT_QOS_0_AT_MOST_ONCE},
		{.topic = utf8(t_max_set), .qos = MQTT_QOS_0_AT_MOST_ONCE},
		{.topic = utf8(t_identify), .qos = MQTT_QOS_0_AT_MOST_ONCE},
	};
	struct mqtt_subscription_list list = {
		.list = subs, .list_count = ARRAY_SIZE(subs), .message_id = 1};
	int rc = mqtt_subscribe(&client, &list);

	rc = rc ?: publish_discovery();
	for (int i = 0; rc == 0 && i < relay_count(); i++) {
		rc = publish_relay_discovery(i);
		rc = rc ?: publish_relay_auto_discovery(i);
	}
	rc = rc ?: publish_update_discovery();
	rc = rc ?: publish_fx_discovery();
	rc = rc ?: publish_progress_discovery();
	rc = rc ?: publish_settings_discovery();
	rc = rc ?: publish_climate_discovery();
	for (int i = 0; rc == 0 && i < ARRAY_SIZE(sensors); i++) {
		rc = publish_sensor_discovery(i);
	}
	rc = rc ?: publish(t_status, "online", true);
	rc = rc ?: publish_diag();
	rc = rc ?: publish_version();
	rc = rc ?: publish_state();
	rc = rc ?: publish_settings();
	atomic_clear(&settings_dirty);
	atomic_clear(&climate_dirty);
	rc = rc ?: publish_climate();
	for (int i = 0; rc == 0 && i < relay_count(); i++) {
		rc = publish_relay(i);
		rc = rc ?: publish_relay_auto(i);
	}
	atomic_clear(&relay_dirty);
	atomic_clear(&relay_auto_dirty);
	return rc;
}

static void session(void)
{
	struct zsock_pollfd fd = {.events = ZSOCK_POLLIN};
	bool ready = false;
	int64_t next_diag = 0;

	while (!closed && atomic_get(&online)) {
		task_wdt_feed(wdt_ch);
		fd.fd = client.transport.tcp.sock;
		int ka = mqtt_keepalive_time_left(&client);
		int n = zsock_poll(&fd, 1, ka >= 0 ? MIN(POLL_MS, ka) : POLL_MS);
		int rc = 0;

		if (n > 0) {
			rc = mqtt_input(&client);
		}
		if (rc == 0 && !closed) {
			rc = mqtt_live(&client);
			rc = rc == -EAGAIN ? 0 : rc;
		}
		if (rc == 0 && connected && !ready) {
			LOG_INF("connected to %s:%u", app_cfg.mqtt_host, app_cfg.mqtt_port);
			rc = on_connected();
			ready = true;
			atomic_set(&session_ready, 1);
			if (rc == 0) {
				health_image_ok();
			}
			next_diag = k_uptime_get() + DIAG_MS;
		}
		if (rc == 0 && ready &&
		    (k_uptime_get() >= next_diag || atomic_cas(&diag_dirty, 1, 0))) {
			rc = publish_diag();
			next_diag += DIAG_MS;
		}
		if (rc == 0 && ready && atomic_cas(&version_dirty, 1, 0)) {
			rc = publish_version();
		}
		if (rc == 0 && ready && atomic_cas(&state_dirty, 1, 0)) {
			rc = publish_state();
		}
		if (rc == 0 && ready && atomic_cas(&settings_dirty, 1, 0)) {
			rc = publish_settings();
		}
		if (rc == 0 && ready && atomic_cas(&climate_dirty, 1, 0)) {
			rc = publish_climate();
		}
		for (int i = 0; rc == 0 && ready && i < relay_count(); i++) {
			if (atomic_test_and_clear_bit(&relay_dirty, i)) {
				rc = publish_relay(i);
			}
			if (rc == 0 && atomic_test_and_clear_bit(&relay_auto_dirty, i)) {
				rc = publish_relay_auto(i);
			}
		}
		if (ready && atomic_get(&going_down)) {
			say_offline();
			k_sem_give(&down_done);
			break;
		}
		if (rc) {
			LOG_WRN("connection error: %d", rc);
			break;
		}
	}
	atomic_clear(&session_ready);
}

static void mqtt_thread(void)
{
	const char *id = app_device_id();

	mqtt_self = k_current_get();
	snprintf(t_base, sizeof(t_base), "%s/%s", app_cfg.topic_prefix, id);
	snprintf(t_status, sizeof(t_status), "%s/status", t_base);
	snprintf(t_state, sizeof(t_state), "%s/state", t_base);
	snprintf(t_set, sizeof(t_set), "%s/set", t_base);
	snprintf(t_diag, sizeof(t_diag), "%s/diag", t_base);
	snprintf(t_relay_set, sizeof(t_relay_set), "%s/relay/+/set", t_base);
	snprintf(t_relay_auto_set, sizeof(t_relay_auto_set), "%s/relay/+/auto/set", t_base);
	snprintf(t_version, sizeof(t_version), "%s/version", t_base);
	snprintf(t_restart, sizeof(t_restart), "%s/restart", t_base);
	snprintf(t_install, sizeof(t_install), "%s/update/install", t_base);
	snprintf(t_climate, sizeof(t_climate), "%s/climate", t_base);
	snprintf(t_speed, sizeof(t_speed), "%s/fx/speed", t_base);
	snprintf(t_speed_set, sizeof(t_speed_set), "%s/set", t_speed);
	snprintf(t_reverse, sizeof(t_reverse), "%s/fx/reverse", t_base);
	snprintf(t_reverse_set, sizeof(t_reverse_set), "%s/set", t_reverse);
	snprintf(t_progress_set, sizeof(t_progress_set), "%s/progress/set", t_base);
	snprintf(t_boot, sizeof(t_boot), "%s/boot", t_base);
	snprintf(t_boot_set, sizeof(t_boot_set), "%s/set", t_boot);
	snprintf(t_max, sizeof(t_max), "%s/max", t_base);
	snprintf(t_max_set, sizeof(t_max_set), "%s/set", t_max);
	snprintf(t_identify, sizeof(t_identify), "%s/identify", t_base);
	wdt_ch = health_wdt_add(WDT_MS, "mqtt");
	snprintf(t_config, sizeof(t_config), "%s/light/zled_%s/config",
		 app_cfg.discovery_prefix, id);

	for (;;) {
		task_wdt_feed(wdt_ch);
		if (atomic_get(&going_down)) {
			k_sleep(K_SECONDS(1)); /* the reboot is coming */
			continue;
		}
		if (!atomic_get(&online)) {
			k_sem_take(&net_up, K_SECONDS(60));
			continue;
		}
		if (resolve() == 0 && connect_broker() == 0) {
			session();
			mqtt_abort(&client);
			LOG_INF("disconnected");
		}
		k_sleep(RETRY_DELAY);
	}
}

K_THREAD_DEFINE(mqtt_tid, 4096, mqtt_thread, NULL, NULL, NULL, 7, 0, SYS_FOREVER_MS);

static struct net_mgmt_event_callback l4_cb;

static void l4_event(struct net_mgmt_event_callback *cb, uint64_t event, struct net_if *iface)
{
	if (event == NET_EVENT_L4_CONNECTED) {
		LOG_INF("network up");
		atomic_set(&online, 1);
		k_sem_give(&net_up);
	} else if (event == NET_EVENT_L4_DISCONNECTED) {
		LOG_INF("network down");
		atomic_set(&online, 0);
	}
}

void mqtt_ha_state_changed(void)
{
	atomic_set(&state_dirty, 1);
}

void mqtt_ha_relay_changed(int idx)
{
	atomic_set_bit(&relay_dirty, idx);
}

void mqtt_ha_fota_progress(int pct)
{
	atomic_set(&fota_pct, pct);
	atomic_set(&version_dirty, 1);
}

void mqtt_ha_relay_auto_changed(int idx)
{
	atomic_set_bit(&relay_auto_dirty, idx);
}

void mqtt_ha_start(void)
{
	net_mgmt_init_event_callback(&l4_cb, l4_event,
				     NET_EVENT_L4_CONNECTED | NET_EVENT_L4_DISCONNECTED);
	net_mgmt_add_event_callback(&l4_cb);
	conn_mgr_mon_resend_status();
	k_thread_start(mqtt_tid);
}

void mqtt_ha_settings_changed(void)
{
	atomic_set(&settings_dirty, 1);
}

void mqtt_ha_climate_changed(void)
{
	atomic_set(&climate_dirty, 1);
}

void mqtt_ha_going_down(void)
{
	bool up = atomic_get(&session_ready);

	atomic_set(&going_down, 1);
	if (!up) {
		return;
	}
	if (k_current_get() == mqtt_self) {
		say_offline(); /* from a command handled on the MQTT thread */
		return;
	}
	k_sem_take(&down_done, K_SECONDS(3));
}

void mqtt_ha_clock_changed(void)
{
	atomic_set(&diag_dirty, 1);
}
