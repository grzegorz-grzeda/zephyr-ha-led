# SPDX-License-Identifier: Apache-2.0
# Pure logic of the app on native_sim: west twister -T tests -p native_sim/native/64
cmake_minimum_required(VERSION 3.20.0)
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(zled_unit)

set(APP ${CMAKE_CURRENT_SOURCE_DIR}/../../src)
target_include_directories(app PRIVATE ${APP})
target_sources(app PRIVATE
	src/test_tz.c
	src/test_progress.c
	src/test_tenths.c
	src/test_policy.c
	src/test_form.c
	src/test_fota.c
	src/test_led.c
	${APP}/tz.c
	${APP}/progress.c
	${APP}/tenths.c
	${APP}/policy.c
	${APP}/form.c
	${APP}/fota_image.c
	${APP}/led_fx.c
)
