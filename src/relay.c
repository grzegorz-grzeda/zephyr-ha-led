/* SPDX-License-Identifier: Apache-2.0 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zephyr/kernel.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/logging/log.h>
#include <zephyr/shell/shell.h>

#include "app.h"

LOG_MODULE_REGISTER(relay, LOG_LEVEL_INF);

#define USER_NODE DT_PATH(zephyr_user)

static const struct gpio_dt_spec relays[] = {
	DT_FOREACH_PROP_ELEM_SEP(USER_NODE, relay_gpios, GPIO_DT_SPEC_GET_BY_IDX, (,))
};
static atomic_t states;

/* Auto-off: one timer per relay. */
static struct relay_timer {
	struct k_work_delayable work;
	int idx;
} timers[ARRAY_SIZE(relays)];

static void timer_handler(struct k_work *work)
{
	struct relay_timer *t = CONTAINER_OF(k_work_delayable_from_work(work),
					     struct relay_timer, work);

	LOG_INF("relay %d: timer done", t->idx + 1);
	relay_set(t->idx, false);
}

int relay_count(void)
{
	return ARRAY_SIZE(relays);
}

bool relay_get(int idx)
{
	return atomic_test_bit(&states, idx);
}

static int set(int idx, bool on, uint32_t seconds)
{
	if (idx < 0 || idx >= relay_count()) {
		return -EINVAL;
	}
	int rc = gpio_pin_set_dt(&relays[idx], on);

	if (rc == 0) {
		seconds = seconds ?: app_cfg.relay_auto_s[idx];
		if (on && seconds) {
			/* (Re)start the timer: switching on again extends it. */
			k_work_reschedule(&timers[idx].work, K_SECONDS(seconds));
		} else if (!on) {
			k_work_cancel_delayable(&timers[idx].work);
		}
		atomic_set_bit_to(&states, idx, on);
		mqtt_ha_relay_changed(idx);
		state_changed();
		LOG_INF("relay %d %s", idx + 1, on ? "on" : "off");
	}
	return rc;
}

int relay_set(int idx, bool on)
{
	return set(idx, on, 0);
}

int relay_on_for(int idx, uint32_t seconds)
{
	return set(idx, true, seconds);
}

int relay_set_auto(int idx, uint32_t seconds)
{
	char key[16], val[8];

	if (idx < 0 || idx >= relay_count()) {
		return -EINVAL;
	}
	app_cfg.relay_auto_s[idx] = MIN(seconds, 86400);
	mqtt_ha_relay_auto_changed(idx);
	snprintf(key, sizeof(key), "relay%d_auto", idx + 1);
	snprintf(val, sizeof(val), "%u", app_cfg.relay_auto_s[idx]);
	return app_config_save(key, val);
}

int relay_init(void)
{
	BUILD_ASSERT(ARRAY_SIZE(relays) <= ARRAY_SIZE(app_cfg.relay_boot));

	for (int i = 0; i < relay_count(); i++) {
		timers[i].idx = i;
		k_work_init_delayable(&timers[i].work, timer_handler);
	}
	for (int i = 0; i < relay_count(); i++) {
		/* Off first; on only if its boot policy says so (default off). */
		int rc = gpio_pin_configure_dt(&relays[i], GPIO_OUTPUT_INACTIVE);

		if (rc) {
			LOG_ERR("relay %d: %d", i + 1, rc);
			return rc;
		}
		if (boot_policy_apply(app_cfg.relay_boot[i], state_saved_relay(i))) {
			relay_set(i, true);
		}
	}
	return 0;
}

static int relay_boot(const struct shell *sh, size_t argc, char **argv)
{
	if (argc >= 3) {
		int idx = (int)strtol(argv[2], NULL, 10) - 1;
		int p = argc == 4 ? boot_policy_parse(argv[3]) : 0;
		char key[16];

		if (idx < 0 || idx >= relay_count() || p < 0) {
			shell_error(sh, "relay boot <1-%d> [off|on|last]", relay_count());
			return -EINVAL;
		}
		if (argc == 4) {
			app_cfg.relay_boot[idx] = (uint8_t)p;
			snprintf(key, sizeof(key), "relay%d_boot", idx + 1);
			p = app_config_save_policy(key, (uint8_t)p);
			if (p) {
				shell_error(sh, "failed: %d", p);
				return p;
			}
		}
	}
	for (int i = 0; i < relay_count(); i++) {
		shell_print(sh, "relay %d at boot: %s", i + 1,
			    boot_policy_name(app_cfg.relay_boot[i]));
	}
	return 0;
}

static int relay_auto(const struct shell *sh, size_t argc, char **argv)
{
	if (argc >= 3) {
		int idx = (int)strtol(argv[2], NULL, 10) - 1;

		if (idx < 0 || idx >= relay_count()) {
			shell_error(sh, "relay auto <1-%d> [seconds]", relay_count());
			return -EINVAL;
		}
		if (argc == 4) {
			int rc = relay_set_auto(idx, strtoul(argv[3], NULL, 10));

			if (rc) {
				shell_error(sh, "failed: %d", rc);
				return rc;
			}
		}
	}
	for (int i = 0; i < relay_count(); i++) {
		if (app_cfg.relay_auto_s[i]) {
			shell_print(sh, "relay %d auto-off: %u s", i + 1, app_cfg.relay_auto_s[i]);
		} else {
			shell_print(sh, "relay %d auto-off: never", i + 1);
		}
	}
	return 0;
}

/*
 * Shell: relay | relay <1-n> on [s]|off|toggle | relay boot [<1-n> [off|on|last]] |
 * relay auto [<1-n> [s]]
 */
static int cmd_relay(const struct shell *sh, size_t argc, char **argv)
{
	if (argc >= 2 && !strcmp(argv[1], "boot")) {
		return relay_boot(sh, argc, argv);
	}
	if (argc >= 2 && !strcmp(argv[1], "auto")) {
		return relay_auto(sh, argc, argv);
	}
	if (argc == 4 && !strcmp(argv[2], "on")) {
		int rc = relay_on_for((int)strtol(argv[1], NULL, 10) - 1,
				      strtoul(argv[3], NULL, 10));

		if (rc) {
			shell_error(sh, "relay %s: %d", argv[1], rc);
			return rc;
		}
	} else if (argc == 3) {
		int idx = (int)strtol(argv[1], NULL, 10) - 1;
		bool on = !strcmp(argv[2], "on") ||
			  (!strcmp(argv[2], "toggle") && !relay_get(idx));

		if (strcmp(argv[2], "on") && strcmp(argv[2], "off") && strcmp(argv[2], "toggle")) {
			shell_error(sh, "use on, off or toggle");
			return -EINVAL;
		}
		int rc = relay_set(idx, on);

		if (rc) {
			shell_error(sh, "relay %s: %d", argv[1], rc);
			return rc;
		}
	} else if (argc != 1) {
		shell_help(sh);
		return -EINVAL;
	}
	for (int i = 0; i < relay_count(); i++) {
		shell_print(sh, "relay %d (GPIO%u): %s", i + 1, relays[i].pin,
			    relay_get(i) ? "on" : "off");
	}
	return 0;
}

SHELL_CMD_ARG_REGISTER(relay, NULL,
		       "Relays: relay [<1-n> on [s]|off|toggle] | relay boot [<1-n> [off|on|last]] |"
		       " relay auto [<1-n> [s]]",
		       cmd_relay, 1, 3);
