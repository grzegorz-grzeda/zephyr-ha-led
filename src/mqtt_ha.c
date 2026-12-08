/* SPDX-License-Identifier: Apache-2.0 */
/*
 * MQTT client + Home Assistant MQTT discovery (JSON schema light).
 *
 *   <prefix>/<id>/status   online/offline (retained, LWT)
 *   <prefix>/<id>/state    {"state":"ON","brightness":..,"color":{..}} (retained)
 *   <prefix>/<id>/set      commands from HA, same JSON
 *   <prefix>/<id>/relay/<n>/state   ON/OFF (retained), n = 1..4
 *   <prefix>/<id>/relay/<n>/set     ON/OFF from HA
 *   <prefix>/<id>/relay/<n>/auto    auto-off seconds, 0 = never (retained)
 *   <prefix>/<id>/relay/<n>/auto/set  new auto-off from HA
 *   <prefix>/<id>/fx/speed     effect speed in % (retained), .../fx/speed/set from HA
 *   <prefix>/<id>/fx/reverse   ON/OFF effects run backwards (retained), .../set from HA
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
 *   <discovery>/sensor/zled_<id>_{temperature,humidity}/config  with an SHT3x (retained)
 *   <discovery>/update/zled_<id>/config           firmware version (retained)
 *   <discovery>/button/zled_<id>_restart/config   restart (retained)
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/data/json.h>
#include <zephyr/net/conn_mgr_monitor.h>
#include <zephyr/net/mqtt.h>
#include <zephyr/net/net_mgmt.h>
#include <zephyr/net/socket.h>
#include <zephyr/random/random.h>
#include <zephyr/sys/reboot.h>
#include <zephyr/app_version.h>
#include <zephyr/task_wdt/task_wdt.h>

#include "app.h"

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
static int wdt_ch = -1;
static char payload[1152];

static K_SEM_DEFINE(net_up, 0, 1);
static atomic_t online;
static atomic_t state_dirty;
static atomic_t relay_dirty; /* bit per relay */
static atomic_t relay_auto_dirty; /* bit per relay */
static atomic_t fx_dirty;
static atomic_t climate_dirty;
static atomic_t fota_pct = ATOMIC_INIT(-1);
static atomic_t version_dirty;
static atomic_t diag_dirty;
static bool connected, closed;

/* ---- JSON command from HA ---- */
struct color {
	int32_t r, g, b;
};
struct command {
	const char *state;
	int32_t brightness;
	struct color color;
	const char *effect;
	struct json_obj_token transition; /* seconds, may have a fraction */
};
static const struct json_obj_descr color_descr[] = {
	JSON_OBJ_DESCR_PRIM(struct color, r, JSON_TOK_NUMBER),
	JSON_OBJ_DESCR_PRIM(struct color, g, JSON_TOK_NUMBER),
	JSON_OBJ_DESCR_PRIM(struct color, b, JSON_TOK_NUMBER),
};
static const struct json_obj_descr command_descr[] = {
	JSON_OBJ_DESCR_PRIM(struct command, state, JSON_TOK_STRING),
	JSON_OBJ_DESCR_PRIM(struct command, brightness, JSON_TOK_NUMBER),
	JSON_OBJ_DESCR_OBJECT(struct command, color, color_descr),
	JSON_OBJ_DESCR_PRIM(struct command, effect, JSON_TOK_STRING),
	JSON_OBJ_DESCR_PRIM(struct command, transition, JSON_TOK_FLOAT),
};

/* "1.25" seconds → 1250 ms, without floating point; capped at 1 hour. */
static uint32_t seconds_to_ms(const struct json_obj_token *tok)
{
	uint32_t sec = 0, frac_ms = 0, scale = 100;
	bool frac = false;

	for (size_t i = 0; i < tok->length; i++) {
		char c = tok->start[i];

		if (c == '.' && !frac) {
			frac = true;
		} else if (c < '0' || c > '9') {
			break;
		} else if (!frac) {
			sec = MIN(sec * 10 + (c - '0'), 3600U);
		} else {
			frac_ms += (c - '0') * scale; /* digits past ms add 0 */
			scale /= 10;
		}
	}
	return sec * 1000 + frac_ms;
}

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

static int publish_state(void)
{
	struct led_state s = led_get();

	snprintf(payload, sizeof(payload),
		 "{\"state\":\"%s\",\"color_mode\":\"rgb\",\"brightness\":%u,"
		 "\"color\":{\"r\":%u,\"g\":%u,\"b\":%u},\"effect\":\"%s\"}",
		 s.on ? "ON" : "OFF", s.brightness, s.r, s.g, s.b, led_effect_name(s.effect));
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

static int publish_fx(void)
{
	char val[8];

	snprintf(val, sizeof(val), "%u", app_cfg.led_speed);
	int rc = publish(t_speed, val, true);

	return rc ?: publish(t_reverse, app_cfg.led_reverse ? "ON" : "OFF", true);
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
	struct command cmd = {0};
	int fields = json_obj_parse(buf, len, command_descr, ARRAY_SIZE(command_descr), &cmd);

	if (fields < 0) {
		LOG_WRN("bad command JSON: %d", fields);
		return;
	}
	struct led_state s = led_get();

	if (fields & BIT(0)) {
		s.on = !strcmp(cmd.state, "ON");
	}
	if (fields & BIT(1)) {
		s.brightness = CLAMP(cmd.brightness, 0, 255);
	}
	if (fields & BIT(2)) {
		s.r = CLAMP(cmd.color.r, 0, 255);
		s.g = CLAMP(cmd.color.g, 0, 255);
		s.b = CLAMP(cmd.color.b, 0, 255);
	}
	if (fields & BIT(3)) {
		int fx = led_effect_find(cmd.effect);

		if (fx >= 0) {
			s.effect = (uint8_t)fx;
		} else {
			LOG_WRN("unknown effect %s", cmd.effect);
		}
	}
	if (fields & BIT(4)) {
		led_set_fade(&s, seconds_to_ms(&cmd.transition));
	} else {
		led_set(&s); /* default fade */
	}
	atomic_set(&state_dirty, 1);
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
		LOG_WRN("restart requested over MQTT");
		mqtt_disconnect(c, NULL);
		k_sleep(K_MSEC(200));
		sys_reboot(SYS_REBOOT_COLD);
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
	rc = rc ?: publish_climate_discovery();
	for (int i = 0; rc == 0 && i < ARRAY_SIZE(sensors); i++) {
		rc = publish_sensor_discovery(i);
	}
	rc = rc ?: publish(t_status, "online", true);
	rc = rc ?: publish_diag();
	rc = rc ?: publish_version();
	rc = rc ?: publish_state();
	rc = rc ?: publish_fx();
	atomic_clear(&fx_dirty);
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
		if (rc == 0 && ready && atomic_cas(&fx_dirty, 1, 0)) {
			rc = publish_fx();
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
		if (rc) {
			LOG_WRN("connection error: %d", rc);
			break;
		}
	}
}

static void mqtt_thread(void)
{
	const char *id = app_device_id();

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
	wdt_ch = health_wdt_add(WDT_MS, "mqtt");
	snprintf(t_config, sizeof(t_config), "%s/light/zled_%s/config",
		 app_cfg.discovery_prefix, id);

	for (;;) {
		task_wdt_feed(wdt_ch);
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

void mqtt_ha_fx_changed(void)
{
	atomic_set(&fx_dirty, 1);
}

void mqtt_ha_climate_changed(void)
{
	atomic_set(&climate_dirty, 1);
}

void mqtt_ha_clock_changed(void)
{
	atomic_set(&diag_dirty, 1);
}
