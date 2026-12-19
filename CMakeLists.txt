# SPDX-License-Identifier: Apache-2.0
cmake_minimum_required(VERSION 3.20.0)
# The Node core's Zephyr configuration (g2labs-zephyr-node-core, snippets/node-core): Wi-Fi,
# Setup mode, Configuration page, FOTA, SMP, clock, watchdog, shell.
list(APPEND SNIPPET node-core)
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(zephyr_ha_led)

target_sources(app PRIVATE
	src/main.c
	src/fields.c
	src/ha.c
	src/web_app.c
	src/led.c
	src/led_fx.c
	src/relay.c
	src/state.c
	src/climate.c
	src/progress.c
	src/tenths.c
	src/policy.c
	src/light_json.c
)
