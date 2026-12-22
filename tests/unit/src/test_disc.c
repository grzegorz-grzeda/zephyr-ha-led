/* SPDX-License-Identifier: Apache-2.0 */
/*
 * ISSUE-0009: zled's Home Assistant Discovery on the Node core matches what zled v0.20.1
 * published (zled_goldens.h, captured from mqtt_ha.c with fixed inputs), compared per topic as
 * a set. Only the Application entities: the module tests its core ones (Firmware, Restart,
 * diagnostic sensors).
 *
 * The collector follows the module's Discovery plan (node_mqtt_disc_plan(), the pure seam the
 * core runs on a broker connection) with a fake publish: descriptors, then hooks, then the core
 * Firmware entity, whose full/short device block it checks. zled's names are the fixed inputs
 * of the goldens.
 */
#include <errno.h>
#include <string.h>
#include <zephyr/sys/iterable_sections.h>
#include <zephyr/ztest.h>
#include <node/mqtt.h>

#include "node_mqtt_fmt.h"
#include "stubs.h"
#include "zled_goldens.h"

static const struct node_mqtt_names names = {
	.uid = "zled",
	.id = ZG_ID,
	.prefix = "zled",
	.disc = "homeassistant",
	.product = "zled",
	.model = "nanoESP32-C6",
	.app_version = ZG_VERSION,
	.release_url = "https://github.com/grzegorz-grzeda/zephyr-ha-led/releases",
	.release_title = "zephyr-ha-led",
};

#define PUB_MAX 48

static struct {
	char topic[NODE_MQTT_TOPIC_MAX];
	char json[NODE_MQTT_PAYLOAD_MAX];
} pubs[PUB_MAX];
static size_t n_pubs;
static char payload[NODE_MQTT_PAYLOAD_MAX];

static int fake_publish(struct node_mqtt_disc *d, const char *topic, const char *json)
{
	ARG_UNUSED(d);
	zassert_true(n_pubs < PUB_MAX, "more than %d Discovery publishes", PUB_MAX);
	zassert_true(strlen(topic) < sizeof(pubs[0].topic), "topic too long: %s", topic);
	zassert_true(strlen(json) < sizeof(pubs[0].json), "payload too long on %s", topic);
	strcpy(pubs[n_pubs].topic, topic);
	strcpy(pubs[n_pubs].json, json);
	n_pubs++;
	return 0;
}

#define PLAN_MAX 64

/*
 * One connection's Discovery, step by step as node_mqtt_disc_plan() orders it (node_mqtt.c
 * run_step()): ENTITY steps format the descriptor with the plan's full flag, HOOK steps run the
 * hook, the UPDATE step only records whether the core's Firmware entity would carry the full
 * device block (s->full && !d.full_taken). Core steps publish nothing here: the module tests
 * them. Returns whether the Firmware entity would get the full block.
 */
static bool collect(bool climate)
{
	static struct node_mqtt_plan_step plan[PLAN_MAX];
	struct node_mqtt_disc d = {
		.buf = payload, .len = sizeof(payload), .names = &names, .publish = fake_publish};
	struct node_mqtt_plan_in in = {.full_hook = -1, .fota_http = true, .diag = true};
	struct node_entity *first = NULL;
	char topic[NODE_MQTT_TOPIC_MAX];
	bool update_full = true, update_seen = false;
	size_t steps;

	zled_test_climate_present = climate;
	n_pubs = 0;
	STRUCT_SECTION_COUNT(node_entity, &in.entities);
	STRUCT_SECTION_COUNT(node_mqtt_discovery, &in.hooks);
	STRUCT_SECTION_COUNT(node_mqtt_publisher, &in.publishers);
	if (in.entities > 0) {
		STRUCT_SECTION_GET(node_entity, 0, &first);
	}
	in.full_entity = node_mqtt_full_device_index(first, in.entities);
	d.full_taken = in.full_entity >= 0;
	steps = node_mqtt_disc_plan(&in, plan, ARRAY_SIZE(plan));
	zassert_true(steps <= ARRAY_SIZE(plan), "plan of %zu steps", steps);

	for (size_t i = 0; i < steps; i++) {
		const struct node_mqtt_plan_step *s = &plan[i];
		struct node_entity *e;
		struct node_mqtt_discovery *h;

		switch (s->kind) {
		case NODE_MQTT_STEP_ENTITY:
			zassert_false(update_seen, "entity step after the Firmware entity");
			STRUCT_SECTION_GET(node_entity, s->index, &e);
			zassert_true(node_mqtt_fmt_entity(&names, e, s->full, topic, sizeof(topic),
							  payload, sizeof(payload)) > 0,
				     "entity %s_%s", e->component, e->suffix);
			fake_publish(&d, topic, payload);
			break;
		case NODE_MQTT_STEP_HOOK:
			/* every hook before UPDATE, so a hook can still take the full block */
			zassert_false(update_seen, "hook %d after the Firmware entity", s->index);
			STRUCT_SECTION_GET(node_mqtt_discovery, s->index, &h);
			zassert_ok(h->fn(&d), "Discovery hook %d failed", s->index);
			break;
		case NODE_MQTT_STEP_UPDATE:
			update_seen = true;
			update_full = s->full && !d.full_taken;
			break;
		default:
			break;
		}
	}
	zassert_true(update_seen, "the plan has no Firmware entity step");
	return update_full;
}

static bool is_climate_topic(const char *topic)
{
	for (size_t i = 0; i < ARRAY_SIZE(zg_climate_topics); i++) {
		if (!strcmp(topic, zg_climate_topics[i])) {
			return true;
		}
	}
	return false;
}

static const char *published(const char *topic)
{
	const char *found = NULL;

	for (size_t i = 0; i < n_pubs; i++) {
		if (!strcmp(pubs[i].topic, topic)) {
			zassert_is_null(found, "%s published twice", topic);
			found = pubs[i].json;
		}
	}
	return found;
}

/* The collected set equals zled's Application set (minus the climate topics without one). */
static void check_set(bool climate)
{
	size_t want = 0;

	for (size_t i = 0; i < ARRAY_SIZE(zg_disc); i++) {
		const char *got;

		if (zg_disc[i].core || (!climate && is_climate_topic(zg_disc[i].topic))) {
			continue;
		}
		want++;
		got = published(zg_disc[i].topic);
		zassert_not_null(got, "not published: %s", zg_disc[i].topic);
		zassert_str_equal(got, zg_disc[i].json, "payload of %s", zg_disc[i].topic);
	}
	for (size_t i = 0; i < n_pubs; i++) {
		bool known = false;

		for (size_t k = 0; k < ARRAY_SIZE(zg_disc); k++) {
			known |= !zg_disc[k].core && !strcmp(pubs[i].topic, zg_disc[k].topic) &&
				 (climate || !is_climate_topic(pubs[i].topic));
		}
		zassert_true(known, "published, zled did not: %s", pubs[i].topic);
	}
	zassert_equal(n_pubs, want, "%zu Discovery publishes, zled had %zu", n_pubs, want);
}

ZTEST(zled_disc, test_app_discovery_with_climate_sensor_matches_zled)
{
	collect(true);
	check_set(true);
}

ZTEST(zled_disc, test_app_discovery_without_climate_sensor_leaves_out_temperature_and_humidity)
{
	collect(false);
	for (size_t i = 0; i < ARRAY_SIZE(zg_climate_topics); i++) {
		zassert_is_null(published(zg_climate_topics[i]), "%s without a T/RH sensor",
				zg_climate_topics[i]);
	}
	check_set(false);
}

ZTEST(zled_disc, test_light_carries_the_full_device_block_so_the_firmware_entity_stays_short)
{
	const char *light = NULL;
	bool firmware_full = collect(true);

	/* zled: only the light has name/model/sw_version (mqtt_ha.c:152); the update entity has
	 * the short block (:433), so the core must find the block taken. */
	zassert_false(firmware_full, "the core Firmware entity would carry the full device block");
	for (size_t i = 0; i < n_pubs; i++) {
		bool full = strstr(pubs[i].json, "\"sw_version\":") != NULL;

		if (full) {
			zassert_is_null(light, "two entities carry the full device block");
			light = pubs[i].topic;
		}
	}
	zassert_not_null(light, "no entity carries the full device block");
	zassert_str_equal(light, "homeassistant/light/zled_" ZG_ID "/config");
}

ZTEST(zled_disc, test_app_publishes_none_of_the_core_entities)
{
	collect(true);
	for (size_t i = 0; i < ARRAY_SIZE(zg_disc); i++) {
		if (zg_disc[i].core) {
			zassert_is_null(published(zg_disc[i].topic),
					"core entity from the Application (duplicate): %s",
					zg_disc[i].topic);
		}
	}
	zassert_true(n_pubs > 0, "no Application Discovery at all");
}

ZTEST(zled_disc, test_app_subscriptions_are_zleds_command_topics)
{
	size_t want = 0, n = 0;

	for (size_t i = 0; i < ARRAY_SIZE(zg_subs); i++) {
		bool found = false;

		if (zg_subs[i].core) {
			continue;
		}
		want++;
		STRUCT_SECTION_FOREACH(node_mqtt_sub, s) {
			if (!strcmp(s->filter, zg_subs[i].filter)) {
				zassert_false(found, "<base>/%s subscribed twice", s->filter);
				zassert_not_null(s->handler, "<base>/%s has no handler", s->filter);
				found = true;
			}
		}
		zassert_true(found, "not subscribed: <base>/%s", zg_subs[i].filter);
	}
	STRUCT_SECTION_FOREACH(node_mqtt_sub, s) {
		bool known = false;

		for (size_t i = 0; i < ARRAY_SIZE(zg_subs); i++) {
			known |= !zg_subs[i].core && !strcmp(s->filter, zg_subs[i].filter);
		}
		zassert_true(known, "zled did not subscribe <base>/%s", s->filter);
		n++;
	}
	zassert_equal(n, want, "%zu subscriptions, zled had %zu", n, want);
}

/* SPEC-0002: Pressure only with a BMP280; Temperature/Humidity as zled's goldens. */
static const char zg_pressure_topic[] = "homeassistant/sensor/zled_404cca57c89c_pressure/config";

ZTEST(zled_disc, test_pressure_entity_only_with_a_bmp280)
{
	const char *p;

	collect(true);
	zassert_is_null(published(zg_pressure_topic), "Pressure without a BMP280");

	zled_test_pressure = true;
	collect(true);
	p = published(zg_pressure_topic);
	zassert_not_null(p, "no Pressure with a BMP280");
	zassert_not_null(strstr(p, "\"device_class\":\"atmospheric_pressure\""), "%s", p);
	zassert_not_null(strstr(p, "\"unit_of_measurement\":\"hPa\""), "%s", p);
	zassert_not_null(strstr(p, "\"state_class\":\"measurement\""), "%s", p);
	zassert_not_null(strstr(p, "\"unique_id\":\"zled_404cca57c89c_pressure\""), "%s", p);
	zassert_not_null(strstr(p, "value_json.pressure"), "%s", p);
	for (size_t i = 0; i < ARRAY_SIZE(zg_climate_topics); i++) {
		zassert_not_null(published(zg_climate_topics[i]), "%s", zg_climate_topics[i]);
	}
}

ZTEST(zled_disc, test_bmp280_alone_gives_pressure_but_no_temperature_or_humidity)
{
	zled_test_pressure = true;
	collect(false);
	zassert_not_null(published(zg_pressure_topic));
	for (size_t i = 0; i < ARRAY_SIZE(zg_climate_topics); i++) {
		zassert_is_null(published(zg_climate_topics[i]), "%s", zg_climate_topics[i]);
	}
}

static void reset_sensors(void *fixture)
{
	ARG_UNUSED(fixture);
	zled_test_pressure = false;
	zled_test_climate_name = NULL;
}

ZTEST_SUITE(zled_disc, NULL, NULL, reset_sensors, reset_sensors, NULL);
