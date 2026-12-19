# SPDX-License-Identifier: Apache-2.0
# Pure logic of the app on native_sim: west twister -T tests -p native_sim/native/64
# Needs the Node core: -x ZEPHYR_EXTRA_MODULES=<g2labs-zephyr-node-core> (or the west pin).
cmake_minimum_required(VERSION 3.20.0)
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(zled_unit)

set(APP ${CMAKE_CURRENT_SOURCE_DIR}/../../src)
target_include_directories(app PRIVATE ${APP})
# The module's private seams the tests drive like the core does: node_mqtt_fmt.h (Discovery
# context names, full device placement) and node_web.h (page renderer).
target_include_directories(app PRIVATE ${ZEPHYR_G2LABS_ZEPHYR_NODE_CORE_MODULE_DIR}/src)
target_sources(app PRIVATE
	# App logic (stays in zled)
	src/test_progress.c
	src/test_tenths.c
	src/test_policy.c
	src/test_led.c
	src/test_led_count.c
	# ISSUE-0009: zled on the Node core (goldens: src/zled_goldens.h)
	src/test_disc.c
	src/test_fields.c
	src/test_web.c
	src/stubs.c
	${APP}/progress.c
	${APP}/tenths.c
	${APP}/policy.c
	${APP}/led_fx.c
	# zled's declarations on the module seams (pure: no kernel or driver calls)
	${APP}/fields.c
	${APP}/ha.c
	${APP}/web_app.c
)
