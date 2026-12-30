/*
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * GENERATED: zled v0.20.1 (zephyr-ha-led d278448) goldens for ISSUE-0009 (do not edit).
 *
 * A host program compiled the origin code verbatim (sed line ranges):
 *   Discovery: src/mqtt_ha.c:134-156 (light), :166-182 (relay switch),
 *     :184-216 (diagnostic sensors), :233-252 (relay auto-off), :267-294 (fx speed,
 *     fx reverse), :297-336 (boot select, max number, identify button),
 *     :339-356 (progress), :372-402 (climate), :420-446 (update, restart);
 *     publish order of on_connected() :691-703; topics from mqtt_thread() :794-817;
 *     subscriptions :674-686.
 *   Page: src/web.c:64-152 (out_*), :220-221 (tabs), :236-239 (section),
 *     :271-275 (nav), :278-281 (Device card), :317-367 (Light, Relays, Sensor).
 *   Effects src/led.c:61-66, :435-443; pins src/led.c:52; policies src/policy.c;
 *   tenths src/tenths.c:13-17; struct app_config src/app.h:21-43.
 * Fixed inputs: Device ID 404cca57c89c, topic prefix zled, discovery prefix
 * homeassistant, version 0.20.1, 4 relays (boards/esp32c6_devkitc_esp32c6_hpcore.overlay
 * relay-gpios GPIO18-21), SHT3x present (and absent for the Sensor tab variant).
 * core = published by the module's core (not an app entity); tests use core == false.
 */

#ifndef ZLED_GOLDENS_H_
#define ZLED_GOLDENS_H_

#include <stdbool.h>

#define ZG_ID "404cca57c89c"
#define ZG_VERSION "0.20.1"

struct zg_disc {
	bool core;
	const char *topic;
	const char *json;
};

/* Every Discovery publish of on_connected() (mqtt_ha.c:691-703), climate present. */
static const struct zg_disc zg_disc[] = {
	{.core = false, .topic =
		"homeassistant/light/zled_404cca57c89c/config",
	 .json =
		"{\"name\":null,\"unique_id\":\"zled_404cca57c89c\",\"schema\":\"json\",\"command"
		"_topic\":\"zled/404cca57c89c/set\",\"state_topic\":\"zled/404cca57c89c/state\",\""
		"availability_topic\":\"zled/404cca57c89c/status\",\"brightness\":true,\"supporte"
		"d_color_modes\":[\"rgb\"],\"effect\":true,\"effect_list\":[\"None\",\"Rainbow\","
		"\"Breathe\",\"Chase\",\"Fire\",\"Candle\",\"Strobe\",\"Twinkle\",\"Comet\",\"The"
		"ater\",\"Scanner\",\"Wipe\",\"Meteor rain\",\"Color cycle\",\"Aurora\",\"Gradien"
		"t\",\"Lava\",\"Sunrise\",\"Sunset\",\"Police\",\"Sparkle\",\"Heartbeat\",\"Progr"
		"ess\"],\"device\":{\"identifiers\":[\"zled_404cca57c89c\"],\"name\":\"zled 404cc"
		"a57c89c\",\"model\":\"nanoESP32-C6\",\"sw_version\":\"0.20.1\"}}"},
	{.core = false, .topic =
		"homeassistant/switch/zled_404cca57c89c_relay1/config",
	 .json =
		"{\"name\":\"Relay 1\",\"unique_id\":\"zled_404cca57c89c_relay1\",\"command_topic"
		"\":\"zled/404cca57c89c/relay/1/set\",\"state_topic\":\"zled/404cca57c89c/relay/1"
		"/state\",\"availability_topic\":\"zled/404cca57c89c/status\",\"device\":{\"ident"
		"ifiers\":[\"zled_404cca57c89c\"]}}"},
	{.core = false, .topic =
		"homeassistant/number/zled_404cca57c89c_relay1_auto/config",
	 .json =
		"{\"name\":\"Relay 1 auto-off\",\"unique_id\":\"zled_404cca57c89c_relay1_auto\",\""
		"entity_category\":\"config\",\"icon\":\"mdi:timer-outline\",\"min\":0,\"max\":86"
		"400,\"step\":1,\"mode\":\"box\",\"unit_of_measurement\":\"s\",\"device_class\":\""
		"duration\",\"command_topic\":\"zled/404cca57c89c/relay/1/auto/set\",\"state_topi"
		"c\":\"zled/404cca57c89c/relay/1/auto\",\"availability_topic\":\"zled/404cca57c89"
		"c/status\",\"device\":{\"identifiers\":[\"zled_404cca57c89c\"]}}"},
	{.core = false, .topic =
		"homeassistant/switch/zled_404cca57c89c_relay2/config",
	 .json =
		"{\"name\":\"Relay 2\",\"unique_id\":\"zled_404cca57c89c_relay2\",\"command_topic"
		"\":\"zled/404cca57c89c/relay/2/set\",\"state_topic\":\"zled/404cca57c89c/relay/2"
		"/state\",\"availability_topic\":\"zled/404cca57c89c/status\",\"device\":{\"ident"
		"ifiers\":[\"zled_404cca57c89c\"]}}"},
	{.core = false, .topic =
		"homeassistant/number/zled_404cca57c89c_relay2_auto/config",
	 .json =
		"{\"name\":\"Relay 2 auto-off\",\"unique_id\":\"zled_404cca57c89c_relay2_auto\",\""
		"entity_category\":\"config\",\"icon\":\"mdi:timer-outline\",\"min\":0,\"max\":86"
		"400,\"step\":1,\"mode\":\"box\",\"unit_of_measurement\":\"s\",\"device_class\":\""
		"duration\",\"command_topic\":\"zled/404cca57c89c/relay/2/auto/set\",\"state_topi"
		"c\":\"zled/404cca57c89c/relay/2/auto\",\"availability_topic\":\"zled/404cca57c89"
		"c/status\",\"device\":{\"identifiers\":[\"zled_404cca57c89c\"]}}"},
	{.core = false, .topic =
		"homeassistant/switch/zled_404cca57c89c_relay3/config",
	 .json =
		"{\"name\":\"Relay 3\",\"unique_id\":\"zled_404cca57c89c_relay3\",\"command_topic"
		"\":\"zled/404cca57c89c/relay/3/set\",\"state_topic\":\"zled/404cca57c89c/relay/3"
		"/state\",\"availability_topic\":\"zled/404cca57c89c/status\",\"device\":{\"ident"
		"ifiers\":[\"zled_404cca57c89c\"]}}"},
	{.core = false, .topic =
		"homeassistant/number/zled_404cca57c89c_relay3_auto/config",
	 .json =
		"{\"name\":\"Relay 3 auto-off\",\"unique_id\":\"zled_404cca57c89c_relay3_auto\",\""
		"entity_category\":\"config\",\"icon\":\"mdi:timer-outline\",\"min\":0,\"max\":86"
		"400,\"step\":1,\"mode\":\"box\",\"unit_of_measurement\":\"s\",\"device_class\":\""
		"duration\",\"command_topic\":\"zled/404cca57c89c/relay/3/auto/set\",\"state_topi"
		"c\":\"zled/404cca57c89c/relay/3/auto\",\"availability_topic\":\"zled/404cca57c89"
		"c/status\",\"device\":{\"identifiers\":[\"zled_404cca57c89c\"]}}"},
	{.core = false, .topic =
		"homeassistant/switch/zled_404cca57c89c_relay4/config",
	 .json =
		"{\"name\":\"Relay 4\",\"unique_id\":\"zled_404cca57c89c_relay4\",\"command_topic"
		"\":\"zled/404cca57c89c/relay/4/set\",\"state_topic\":\"zled/404cca57c89c/relay/4"
		"/state\",\"availability_topic\":\"zled/404cca57c89c/status\",\"device\":{\"ident"
		"ifiers\":[\"zled_404cca57c89c\"]}}"},
	{.core = false, .topic =
		"homeassistant/number/zled_404cca57c89c_relay4_auto/config",
	 .json =
		"{\"name\":\"Relay 4 auto-off\",\"unique_id\":\"zled_404cca57c89c_relay4_auto\",\""
		"entity_category\":\"config\",\"icon\":\"mdi:timer-outline\",\"min\":0,\"max\":86"
		"400,\"step\":1,\"mode\":\"box\",\"unit_of_measurement\":\"s\",\"device_class\":\""
		"duration\",\"command_topic\":\"zled/404cca57c89c/relay/4/auto/set\",\"state_topi"
		"c\":\"zled/404cca57c89c/relay/4/auto\",\"availability_topic\":\"zled/404cca57c89"
		"c/status\",\"device\":{\"identifiers\":[\"zled_404cca57c89c\"]}}"},
	{.core = true, .topic =
		"homeassistant/update/zled_404cca57c89c/config",
	 .json =
		"{\"name\":\"Firmware\",\"unique_id\":\"zled_404cca57c89c_fw\",\"entity_category\""
		":\"diagnostic\",\"device_class\":\"firmware\",\"state_topic\":\"zled/404cca57c89"
		"c/version\",\"latest_version_topic\":\"zled/latest\",\"release_url\":\"https://g"
		"ithub.com/grzegorz-grzeda/zephyr-ha-led/releases\",\"title\":\"zephyr-ha-led\",\""
		"command_topic\":\"zled/404cca57c89c/update/install\",\"payload_install\":\"insta"
		"ll\",\"availability_topic\":\"zled/404cca57c89c/status\",\"device\":{\"identifie"
		"rs\":[\"zled_404cca57c89c\"]}}"},
	{.core = true, .topic =
		"homeassistant/button/zled_404cca57c89c_restart/config",
	 .json =
		"{\"name\":\"Restart\",\"unique_id\":\"zled_404cca57c89c_restart\",\"entity_categ"
		"ory\":\"config\",\"device_class\":\"restart\",\"command_topic\":\"zled/404cca57c"
		"89c/restart\",\"availability_topic\":\"zled/404cca57c89c/status\",\"device\":{\""
		"identifiers\":[\"zled_404cca57c89c\"]}}"},
	{.core = false, .topic =
		"homeassistant/number/zled_404cca57c89c_fx_speed/config",
	 .json =
		"{\"name\":\"Effect speed\",\"unique_id\":\"zled_404cca57c89c_fx_speed\",\"entity"
		"_category\":\"config\",\"icon\":\"mdi:speedometer\",\"min\":10,\"max\":400,\"ste"
		"p\":5,\"unit_of_measurement\":\"%\",\"command_topic\":\"zled/404cca57c89c/fx/spe"
		"ed/set\",\"state_topic\":\"zled/404cca57c89c/fx/speed\",\"availability_topic\":\""
		"zled/404cca57c89c/status\",\"device\":{\"identifiers\":[\"zled_404cca57c89c\"]}}"},
	{.core = false, .topic =
		"homeassistant/switch/zled_404cca57c89c_fx_reverse/config",
	 .json =
		"{\"name\":\"Effect reverse\",\"unique_id\":\"zled_404cca57c89c_fx_reverse\",\"en"
		"tity_category\":\"config\",\"icon\":\"mdi:swap-horizontal\",\"command_topic\":\""
		"zled/404cca57c89c/fx/reverse/set\",\"state_topic\":\"zled/404cca57c89c/fx/revers"
		"e\",\"availability_topic\":\"zled/404cca57c89c/status\",\"device\":{\"identifier"
		"s\":[\"zled_404cca57c89c\"]}}"},
	{.core = false, .topic =
		"homeassistant/number/zled_404cca57c89c_progress/config",
	 .json =
		"{\"name\":\"Progress\",\"unique_id\":\"zled_404cca57c89c_progress\",\"icon\":\"m"
		"di:progress-helper\",\"mode\":\"slider\",\"min\":0,\"max\":100,\"step\":1,\"unit"
		"_of_measurement\":\"%\",\"command_topic\":\"zled/404cca57c89c/progress/set\",\"s"
		"tate_topic\":\"zled/404cca57c89c/state\",\"value_template\":\"{{ value_json.prog"
		"ress }}\",\"availability_topic\":\"zled/404cca57c89c/status\",\"device\":{\"iden"
		"tifiers\":[\"zled_404cca57c89c\"]}}"},
	{.core = false, .topic =
		"homeassistant/select/zled_404cca57c89c_boot/config",
	 .json =
		"{\"name\":\"Power-on behavior\",\"unique_id\":\"zled_404cca57c89c_boot\",\"entit"
		"y_category\":\"config\",\"icon\":\"mdi:power-settings\",\"options\":[\"off\",\"o"
		"n\",\"last\"],\"command_topic\":\"zled/404cca57c89c/boot/set\",\"state_topic\":\""
		"zled/404cca57c89c/boot\",\"availability_topic\":\"zled/404cca57c89c/status\",\"d"
		"evice\":{\"identifiers\":[\"zled_404cca57c89c\"]}}"},
	{.core = false, .topic =
		"homeassistant/number/zled_404cca57c89c_max/config",
	 .json =
		"{\"name\":\"Maximum output\",\"unique_id\":\"zled_404cca57c89c_max\",\"entity_ca"
		"tegory\":\"config\",\"icon\":\"mdi:brightness-percent\",\"min\":1,\"max\":100,\""
		"step\":1,\"unit_of_measurement\":\"%\",\"command_topic\":\"zled/404cca57c89c/max"
		"/set\",\"state_topic\":\"zled/404cca57c89c/max\",\"availability_topic\":\"zled/4"
		"04cca57c89c/status\",\"device\":{\"identifiers\":[\"zled_404cca57c89c\"]}}"},
	{.core = false, .topic =
		"homeassistant/button/zled_404cca57c89c_identify/config",
	 .json =
		"{\"name\":\"Identify\",\"unique_id\":\"zled_404cca57c89c_identify\",\"entity_cat"
		"egory\":\"config\",\"device_class\":\"identify\",\"command_topic\":\"zled/404cca"
		"57c89c/identify\",\"availability_topic\":\"zled/404cca57c89c/status\",\"device\""
		":{\"identifiers\":[\"zled_404cca57c89c\"]}}"},
	{.core = false, .topic =
		"homeassistant/sensor/zled_404cca57c89c_temperature/config",
	 .json =
		"{\"name\":\"Temperature\",\"unique_id\":\"zled_404cca57c89c_temperature\",\"devi"
		"ce_class\":\"temperature\",\"unit_of_measurement\":\"°C\",\"state_class\":\"mea"
		"surement\",\"suggested_display_precision\":1,\"state_topic\":\"zled/404cca57c89c"
		"/climate\",\"value_template\":\"{{ value_json.temperature }}\",\"availability_to"
		"pic\":\"zled/404cca57c89c/status\",\"device\":{\"identifiers\":[\"zled_404cca57c"
		"89c\"]}}"},
	{.core = false, .topic =
		"homeassistant/sensor/zled_404cca57c89c_humidity/config",
	 .json =
		"{\"name\":\"Humidity\",\"unique_id\":\"zled_404cca57c89c_humidity\",\"device_cla"
		"ss\":\"humidity\",\"unit_of_measurement\":\"%\",\"state_class\":\"measurement\","
		"\"suggested_display_precision\":1,\"state_topic\":\"zled/404cca57c89c/climate\","
		"\"value_template\":\"{{ value_json.humidity }}\",\"availability_topic\":\"zled/4"
		"04cca57c89c/status\",\"device\":{\"identifiers\":[\"zled_404cca57c89c\"]}}"},
	{.core = true, .topic =
		"homeassistant/sensor/zled_404cca57c89c_rssi/config",
	 .json =
		"{\"name\":\"Wi-Fi signal\",\"unique_id\":\"zled_404cca57c89c_rssi\",\"device_cla"
		"ss\":\"signal_strength\",\"unit_of_measurement\":\"dBm\",\"state_class\":\"measu"
		"rement\",\"entity_category\":\"diagnostic\",\"state_topic\":\"zled/404cca57c89c/"
		"diag\",\"value_template\":\"{{ value_json.rssi }}\",\"availability_topic\":\"zle"
		"d/404cca57c89c/status\",\"device\":{\"identifiers\":[\"zled_404cca57c89c\"]}}"},
	{.core = true, .topic =
		"homeassistant/sensor/zled_404cca57c89c_ssid/config",
	 .json =
		"{\"name\":\"Wi-Fi network\",\"unique_id\":\"zled_404cca57c89c_ssid\",\"icon\":\""
		"mdi:wifi\",\"entity_category\":\"diagnostic\",\"state_topic\":\"zled/404cca57c89"
		"c/diag\",\"value_template\":\"{{ value_json.ssid }}\",\"availability_topic\":\"z"
		"led/404cca57c89c/status\",\"device\":{\"identifiers\":[\"zled_404cca57c89c\"]}}"},
	{.core = true, .topic =
		"homeassistant/sensor/zled_404cca57c89c_ip/config",
	 .json =
		"{\"name\":\"IP address\",\"unique_id\":\"zled_404cca57c89c_ip\",\"icon\":\"mdi:i"
		"p-network\",\"entity_category\":\"diagnostic\",\"state_topic\":\"zled/404cca57c8"
		"9c/diag\",\"value_template\":\"{{ value_json.ip }}\",\"availability_topic\":\"zl"
		"ed/404cca57c89c/status\",\"device\":{\"identifiers\":[\"zled_404cca57c89c\"]}}"},
	{.core = true, .topic =
		"homeassistant/sensor/zled_404cca57c89c_uptime/config",
	 .json =
		"{\"name\":\"Uptime\",\"unique_id\":\"zled_404cca57c89c_uptime\",\"device_class\""
		":\"duration\",\"unit_of_measurement\":\"s\",\"entity_category\":\"diagnostic\",\""
		"state_topic\":\"zled/404cca57c89c/diag\",\"value_template\":\"{{ value_json.upti"
		"me }}\",\"availability_topic\":\"zled/404cca57c89c/status\",\"device\":{\"identi"
		"fiers\":[\"zled_404cca57c89c\"]}}"},
	{.core = true, .topic =
		"homeassistant/sensor/zled_404cca57c89c_reset/config",
	 .json =
		"{\"name\":\"Last reset\",\"unique_id\":\"zled_404cca57c89c_reset\",\"icon\":\"md"
		"i:restart\",\"entity_category\":\"diagnostic\",\"state_topic\":\"zled/404cca57c8"
		"9c/diag\",\"value_template\":\"{{ value_json.reset }}\",\"availability_topic\":\""
		"zled/404cca57c89c/status\",\"device\":{\"identifiers\":[\"zled_404cca57c89c\"]}}"},
	{.core = true, .topic =
		"homeassistant/sensor/zled_404cca57c89c_synced/config",
	 .json =
		"{\"name\":\"Last time sync\",\"unique_id\":\"zled_404cca57c89c_synced\",\"device"
		"_class\":\"timestamp\",\"entity_category\":\"diagnostic\",\"state_topic\":\"zled"
		"/404cca57c89c/diag\",\"value_template\":\"{{ value_json.synced }}\",\"availabili"
		"ty_topic\":\"zled/404cca57c89c/status\",\"device\":{\"identifiers\":[\"zled_404c"
		"ca57c89c\"]}}"},
};

/* Discovery topics present only with an SHT3x (mqtt_ha.c:384-386). */
static const char *const zg_climate_topics[] = {
	"homeassistant/sensor/zled_404cca57c89c_temperature/config",
	"homeassistant/sensor/zled_404cca57c89c_humidity/config",
};

/* Subscriptions (mqtt_ha.c:674-686) under <base>/ ; core = the module's. */
static const struct { bool core; const char *filter; } zg_subs[] = {
	{false, "set"},
	{false, "relay/+/set"},
	{false, "relay/+/auto/set"},
	{true, "restart"},
	{true, "update/install"},
	{false, "fx/speed/set"},
	{false, "fx/reverse/set"},
	{false, "progress/set"},
	{false, "boot/set"},
	{false, "max/set"},
	{false, "identify"},
};

/* App state topics under <base>/ (mqtt_ha.c:128-131, :158-164, :224-231, :254-265,
 * :358-370); for the broker capture, publishers are not host-testable. */
static const char *const zg_state_topics[] = {
	"state", "relay/1/state", "relay/2/state", "relay/3/state", "relay/4/state",
	"relay/1/auto", "relay/2/auto", "relay/3/auto", "relay/4/auto", "fx/speed",
	"fx/reverse", "boot", "max", "climate",
};

static const char zg_nav[] =
	"<nav><label for=t0>Status</label><label for=t1>Wi-Fi</label><label for=t2>MQTT</"
	"label><label for=t3>Light</label><label for=t4>Relays</label><label for=t5>Senso"
	"r</label><label for=t6>Time</label><label for=t7>Firmware</label><label for=t8>A"
	"ccess</label></nav>";

static const char zg_status_card[] =
	"<div class=c><h2>Device</h2><table id=st></table><div class=bt><button form=tk c"
	"lass=b2 name=act value=identify>Identify</button></div><small>Blinks the LEDs wh"
	"ite for 2 s, to find this board. Nothing is saved.</small></div>";

static const char zg_tab_light_def[] =
	"<div class=c><h2>Light</h2><label>Maximum output (%)<input type=number name=max_"
	"bri min=1 max=100 value=100><small>Caps the LEDs; Home Assistant still shows 0-1"
	"00 %.</small></label><label>Data pin<select name=led_pin><option value=8 selecte"
	"d>GPIO8, board LED</option><option value=22>GPIO22, strip connector</option><opt"
	"ion value=0>GPIO0</option><option value=1>GPIO1</option><option value=2>GPIO2</o"
	"ption><option value=3>GPIO3</option><option value=10>GPIO10</option><option valu"
	"e=11>GPIO11</option><option value=23>GPIO23</option></select><small>Only this pi"
	"n gets the data; the board LED stays dark on another.</small></label><label>Numb"
	"er of LEDs<input type=number name=led_count min=1 max=300 value=1><small>1 = a s"
	"ingle LED, such as the board's. A strip: its length.</small></label><label>Defau"
	"lt fade (ms)<input type=number name=fade_ms min=0 max=60000 value=500><small>Whe"
	"n a command gives no transition.</small></label><label>Effect speed (%)<input ty"
	"pe=number name=fx_speed min=10 max=400 value=100><small>100 = normal. Sunrise an"
	"d Sunset take 10 min at 100 %.</small></label><label>Effect direction<select nam"
	"e=fx_reverse><option value=0 selected>From the start</option><option value=1>Fro"
	"m the end</option></select></label><label>At power-on<select name=led_boot><opti"
	"on>off</option><option>on</option><option selected>last</option></select></label"
	"></div>";

static const char zg_tab_relays_def[] =
	/* Each card names its output pin, from relay-gpios (not in zled v0.20.1). */
	"<div class=c><h2>Relay 1</h2><p>Output GPIO18, active high.</p><div class=g><lab"
	"el>At power-on<select name=relay1_boot><option selected>off</option><option>on</"
	"option><option>last</option></select></label><label>Auto-off (s)<input type=numb"
	"er name=relay1_auto min=0 max=86400 value=0><small>0 = never</small></label></di"
	"v></div><div class=c><h2>Relay 2</h2><p>Output GPIO19, active high.</p><div clas"
	"s=g><label>At power-on<select name=relay2_boot><option selected>off</option><opt"
	"ion>on</option><option>last</option></select></label><label>Auto-off (s)<input t"
	"ype=number name=relay2_auto min=0 max=86400 value=0><small>0 = never</small></la"
	"bel></div></div><div class=c><h2>Relay 3</h2><p>Output GPIO20, active high.</p><"
	"div class=g><label>At power-on<select name=relay3_boot><option selected>off</opt"
	"ion><option>on</option><option>last</option></select></label><label>Auto-off (s)"
	"<input type=number name=relay3_auto min=0 max=86400 value=0><small>0 = never</sm"
	"all></label></div></div><div class=c><h2>Relay 4</h2><p>Output GPIO21, active hi"
	"gh.</p><div class=g><label>At power-on<select name=relay4_boot><option selected>"
	"off</option><option>on</option><option>last</option></select></label><label>Auto"
	"-off (s)<input type=number name=relay4_auto min=0 max=86400 value=0><small>0 = n"
	"ever</small></label></div></div>";

static const char zg_tab_sensor_def[] =
	/* SPEC-0002: the note lists every chip zled looks for (was "No SHT3x found ..."). */
	"<div class=c><h2>Temperature and humidity</h2><p>No sensor found at boot (I2C: SD"
	"A GPIO6, SCL GPIO7; SHT3x 0x44/0x45, AHT20 0x38, BMP280 0x76/0x77).</p><div clas"
	"s=g><label>Read every (s)"
	"<input type=number name=th_interval min=10 max=3600 value=30></label><label>Temp"
	"erature offset (°C)<input type=number name=t_offset value=0.0 min=-10.0 max=10."
	"0 step=0.1 required><small>Added to the reading; a sensor near the board reads w"
	"arm.</small></label><label>Humidity offset (%RH)<input type=number name=h_offset"
	" value=0.0 min=-20.0 max=20.0 step=0.1 required></label></div></div>";

static const char zg_tab_light_set[] =
	"<div class=c><h2>Light</h2><label>Maximum output (%)<input type=number name=max_"
	"bri min=1 max=100 value=80><small>Caps the LEDs; Home Assistant still shows 0-10"
	"0 %.</small></label><label>Data pin<select name=led_pin><option value=8>GPIO8, b"
	"oard LED</option><option value=22 selected>GPIO22, strip connector</option><opti"
	"on value=0>GPIO0</option><option value=1>GPIO1</option><option value=2>GPIO2</op"
	"tion><option value=3>GPIO3</option><option value=10>GPIO10</option><option value"
	"=11>GPIO11</option><option value=23>GPIO23</option></select><small>Only this pin"
	" gets the data; the board LED stays dark on another.</small></label><label>Numbe"
	"r of LEDs<input type=number name=led_count min=1 max=300 value=60><small>1 = a s"
	"ingle LED, such as the board's. A strip: its length.</small></label><label>Defau"
	"lt fade (ms)<input type=number name=fade_ms min=0 max=60000 value=1000><small>Wh"
	"en a command gives no transition.</small></label><label>Effect speed (%)<input t"
	"ype=number name=fx_speed min=10 max=400 value=150><small>100 = normal. Sunrise a"
	"nd Sunset take 10 min at 100 %.</small></label><label>Effect direction<select na"
	"me=fx_reverse><option value=0>From the start</option><option value=1 selected>Fr"
	"om the end</option></select></label><label>At power-on<select name=led_boot><opt"
	"ion>off</option><option selected>on</option><option>last</option></select></labe"
	"l></div>";

static const char zg_tab_relays_set[] =
	/* Each card names its output pin, from relay-gpios (not in zled v0.20.1). */
	"<div class=c><h2>Relay 1</h2><p>Output GPIO18, active high.</p><div class=g><lab"
	"el>At power-on<select name=relay1_boot><option selected>off</option><option>on</"
	"option><option>last</option></select></label><label>Auto-off (s)<input type=numb"
	"er name=relay1_auto min=0 max=86400 value=0><small>0 = never</small></label></di"
	"v></div><div class=c><h2>Relay 2</h2><p>Output GPIO19, active high.</p><div clas"
	"s=g><label>At power-on<select name=relay2_boot><option>off</option><option>on</o"
	"ption><option selected>last</option></select></label><label>Auto-off (s)<input t"
	"ype=number name=relay2_auto min=0 max=86400 value=0><small>0 = never</small></la"
	"bel></div></div><div class=c><h2>Relay 3</h2><p>Output GPIO20, active high.</p><"
	"div class=g><label>At power-on<select name=relay3_boot><option selected>off</opt"
	"ion><option>on</option><option>last</option></select></label><label>Auto-off (s)"
	"<input type=number name=relay3_auto min=0 max=86400 value=300><small>0 = never</"
	"small></label></div></div><div class=c><h2>Relay 4</h2><p>Output GPIO21, active "
	"high.</p><div class=g><label>At power-on<select name=relay4_boot><option selecte"
	"d>off</option><option>on</option><option>last</option></select></label><label>Au"
	"to-off (s)<input type=number name=relay4_auto min=0 max=86400 value=0><small>0 ="
	" never</small></label></div></div>";

static const char zg_tab_sensor_set[] =
	"<div class=c><h2>Temperature and humidity</h2><p>SHT3x found.</p><div class=g><l"
	"abel>Read every (s)<input type=number name=th_interval min=10 max=3600 value=60>"
	"</label><label>Temperature offset (°C)<input type=number name=t_offset value=-1"
	".5 min=-10.0 max=10.0 step=0.1 required><small>Added to the reading; a sensor ne"
	"ar the board reads warm.</small></label><label>Humidity offset (%RH)<input type="
	"number name=h_offset value=2.5 min=-20.0 max=20.0 step=0.1 required></label></di"
	"v></div>";

#endif /* ZLED_GOLDENS_H_ */
