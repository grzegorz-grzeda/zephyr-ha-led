/* SPDX-License-Identifier: Apache-2.0 */
/*
 * Configuration page on port 80: every setting under app/ plus the Wi-Fi
 * network. In setup mode (provision.c) it is open and is the captive portal;
 * on the home network it needs the admin password (HTTP Basic, user "admin")
 * and stays off until one is set. Passwords are write-only: an empty field
 * keeps the stored value. Saving validates everything first, stores, reboots.
 *
 * /api/light is the light over HTTP for scripts: GET its state, POST a command,
 * both the JSON of light_json.c. It needs the API token (Authorization: Bearer),
 * made on the Access tab and shown once; without one the API is off.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/app_version.h>
#include <zephyr/net/http/server.h>
#include <zephyr/net/http/service.h>
#include <zephyr/net/socket.h>
#include <zephyr/net/wifi_credentials.h>
#include <zephyr/shell/shell.h>
#include <zephyr/random/random.h>
#include <zephyr/settings/settings.h>
#include <zephyr/sys/base64.h>
#include <zephyr/sys/reboot.h>

#include "app.h"

LOG_MODULE_REGISTER(web, LOG_LEVEL_INF);

#define ADMIN_USER    "admin"
#define PASS_MIN      8
#define BODY_MAX      2048
#define PAGE_MAX      16384
#define AP_URL        "http://192.168.4.1/"
#define FAIL_MAX      5            /* wrong logins in a row before a pause */
#define FAIL_PAUSE_MS (60 * 1000)

/* Per-boot token in the form: another site cannot read it, so it cannot post a
 * working form with the browser's stored login (CSRF). */
static char csrf[33];
/* Random per boot, served open at /alive: the saved page sees the restart end. */
static char boot_id[17];

static char admin_pass[64];
static char api_token[33]; /* 32 hex characters, "" = API off */

/* ---- stored admin password: app/admin (config.c hands it over) ---- */

void web_set_admin(const char *pass)
{
	strncpy(admin_pass, pass, sizeof(admin_pass) - 1);
}

void web_set_token(const char *token)
{
	strncpy(api_token, token, sizeof(api_token) - 1);
}

/* ---- output buffer ---- */

static char page[PAGE_MAX];
static size_t page_len;

static void out(const char *fmt, ...)
{
	va_list ap;
	int n;

	va_start(ap, fmt);
	n = vsnprintf(page + page_len, sizeof(page) - page_len, fmt, ap);
	va_end(ap);
	page_len = MIN(page_len + MAX(n, 0), sizeof(page) - 1);
}

/* HTML-escaped value, for text and attributes. */
static void out_esc(const char *s)
{
	for (; *s; s++) {
		switch (*s) {
		case '&': out("&amp;"); break;
		case '<': out("&lt;"); break;
		case '>': out("&gt;"); break;
		case '"': out("&quot;"); break;
		case '\'': out("&#39;"); break;
		default: out("%c", *s); break;
		}
	}
}

static void out_hint(const char *hint)
{
	if (hint) {
		out("<small>%s</small>", hint);
	}
}

static void out_text(const char *label, const char *name, const char *val, int max,
		     const char *hint)
{
	out("<label>%s<input name=%s maxlength=%d value=\"", label, name, max);
	out_esc(val);
	out("\">");
	out_hint(hint);
	out("</label>");
}

static void out_num(const char *label, const char *name, uint32_t val, uint32_t min, uint32_t max,
		    const char *hint)
{
	out("<label>%s<input type=number name=%s min=%u max=%u value=%u>", label, name, min, max,
	    val);
	out_hint(hint);
	out("</label>");
}

static void out_pass(const char *label, const char *name, bool set, int max, bool required,
		     const char *hint)
{
	out("<label>%s<input type=password name=%s maxlength=%d autocomplete=new-password "
	    "placeholder=\"%s\"%s>",
	    label, name, max, set ? "•••••• unchanged" : "not set", required ? " required" : "");
	out_hint(hint);
	out("</label>");
}

static void out_tenths(const char *label, const char *name, int32_t val, int32_t max,
		       const char *hint)
{
	char v[12], lo[12], hi[12];

	climate_format(v, sizeof(v), val);
	climate_format(lo, sizeof(lo), -max);
	climate_format(hi, sizeof(hi), max);
	out("<label>%s<input type=number name=%s value=%s min=%s max=%s step=0.1 required>",
	    label, name, v, lo, hi);
	out_hint(hint);
	out("</label>");
}

static void out_policy(const char *label, const char *name, uint8_t cur)
{
	out("<label>%s<select name=%s>", label, name);
	for (uint8_t p = BOOT_OFF; p <= BOOT_LAST; p++) {
		out("<option%s>%s</option>", p == cur ? " selected" : "", boot_policy_name(p));
	}
	out("</select></label>");
}

static void ssid_cb(void *arg, const char *ssid, size_t len)
{
	char *dst = arg;

	if (!dst[0]) {
		snprintf(dst, WIFI_SSID_MAX_LEN + 1, "%.*s", (int)len, ssid);
	}
}

static void current_ssid(char *dst)
{
	dst[0] = '\0';
	wifi_credentials_for_each_ssid(ssid_cb, dst);
}

/* Light/dark theme, tabs from radio buttons (no script needed to switch). */
static const char style[] =
	"<style>"
	":root{--bg:#f3f4f7;--card:#fff;--fg:#1d2330;--mut:#6b7280;--line:#dfe2e8;"
	"--acc:#e0731d;--acc2:#fff3e8;--bad:#c62828;--badbg:#fdecea}"
	"@media(prefers-color-scheme:dark){:root{--bg:#111318;--card:#1b1e25;--fg:#e8eaef;"
	"--mut:#9aa1ad;--line:#2c313b;--acc:#ff9a42;--acc2:#2a2118;--badbg:#3a1d1d;--bad:#ff8a80}}"
	"*{box-sizing:border-box}"
	"body{margin:0;background:var(--bg);color:var(--fg);"
	"font:16px/1.45 system-ui,-apple-system,Segoe UI,Roboto,sans-serif}"
	"header{background:linear-gradient(135deg,#e0731d,#c2410c);color:#fff;padding:1.2em 1em}"
	"header h1{margin:0;font-size:1.35em}header p{margin:.2em 0 0;opacity:.85;font-size:.9em}"
	".w{max-width:46em;margin:auto;padding:0 1em}"
	"nav{display:flex;flex-wrap:wrap;gap:.4em;padding:.9em 0 .3em}"
	"nav label{padding:.35em .75em;border-radius:999px;background:var(--card);"
	"border:1px solid var(--line);color:var(--mut);cursor:pointer;font-size:.88em}"
	"input[type=radio]{display:none}section{display:none}"
	".c{background:var(--card);border:1px solid var(--line);border-radius:14px;"
	"padding:1.1em 1.2em;margin:.7em 0;box-shadow:0 1px 3px #0000000d}"
	".c h2{margin:0 0 .6em;font-size:1.05em}.c p{margin:.4em 0;font-size:.95em}"
	"form>label,.c label{display:block;margin:.8em 0;font-weight:500;font-size:.95em}"
	"input:not([type=radio]),select{display:block;width:100%;margin-top:.3em;padding:.6em .7em;"
	"border:1px solid var(--line);border-radius:9px;background:var(--bg);color:var(--fg);"
	"font:inherit}"
	"input:focus,select:focus{outline:2px solid var(--acc);border-color:transparent}"
	"small{display:block;color:var(--mut);font-weight:400;font-size:.84em;margin-top:.25em}"
	".g{display:grid;grid-template-columns:1fr 1fr;gap:0 .8em}"
	"table{width:100%;border-collapse:collapse}td{padding:.45em 0;border-bottom:1px solid "
	"var(--line)}td:last-child{text-align:right;color:var(--mut)}tr:last-child td{border:0}"
	".bar{display:inline-block;width:4em;height:.5em;border-radius:9px;background:var(--line);"
	"margin-left:.5em;vertical-align:middle;overflow:hidden}.bar i{display:block;height:100%;"
	"background:var(--acc)}"
	".m{background:var(--badbg);color:var(--bad);border-radius:10px;padding:.7em 1em;"
	"margin-top:.9em}.ok{background:var(--acc2);color:var(--fg)}"
	".s{position:sticky;bottom:0;background:linear-gradient(transparent,var(--bg) 35%);"
	"padding:1.2em 0 1em}"
	"button{width:100%;padding:.85em;border:0;border-radius:11px;background:var(--acc);"
	"color:#fff;font:600 1em system-ui,sans-serif;cursor:pointer}"
	".bt{display:flex;flex-wrap:wrap;gap:.6em;margin:.9em 0 .4em}"
	".bt button{width:auto;padding:.55em 1.2em;border-radius:9px;font-size:.92em}"
	".bt .b2{background:transparent;color:var(--acc);box-shadow:inset 0 0 0 1px var(--acc)}"
	"</style>";

static void out_head(const char *title)
{
	out("<!DOCTYPE html><html><head><meta charset=utf-8>"
	    "<meta name=viewport content=\"width=device-width,initial-scale=1\">"
	    "<title>%s</title>%s</head><body>",
	    title, style);
}

static const char *const tabs[] = {"Status", "Wi-Fi", "MQTT",     "Light", "Relays",
				   "Sensor", "Time",  "Firmware", "Access"};

static void out_tab_css(void)
{
	out("<style>");
	for (size_t i = 0; i < ARRAY_SIZE(tabs); i++) {
		out("%s#t%u:checked~.w #p%u", i ? "," : "", (unsigned)i, (unsigned)i);
	}
	out("{display:block}");
	for (size_t i = 0; i < ARRAY_SIZE(tabs); i++) {
		out("%s#t%u:checked~.w nav [for=t%u]", i ? "," : "", (unsigned)i, (unsigned)i);
	}
	out("{background:var(--acc);border-color:var(--acc);color:#fff}</style>");
}

static void section(int idx)
{
	out("%s<section id=p%d data-t=%d>", idx ? "</section>" : "", idx, idx);
}

static void render_form(const char *msg)
{
	char ssid[WIFI_SSID_MAX_LEN + 1], diag[384], title[32];
	bool setup = provision_active();
	/* A new device opens on Wi-Fi; an error keeps the user near the form. */
	int first = setup ? 1 : 0;

	current_ssid(ssid);
	diag_json(diag, sizeof(diag));
	/* The SSID is someone else's text: no "</script>" out of it. */
	for (char *c = diag; *c; c++) {
		if (*c == '<' || *c == '>') {
			*c = ' ';
		}
	}
	snprintf(title, sizeof(title), "zled %s", app_device_id());
	page_len = 0;
	out_head(title);
	out_tab_css();
	out("<form method=post action=/save><input type=hidden name=csrf value=%s>", csrf);
	for (size_t i = 0; i < ARRAY_SIZE(tabs); i++) {
		out("<input type=radio name=_t id=t%u%s>", (unsigned)i, (int)i == first ? " checked" : "");
	}
	out("<header><div class=w><h1>zled · %s</h1><p>Firmware %s%s</p></div></header><div class=w>",
	    app_device_id(), APP_VERSION_STRING, setup ? " · setup mode" : "");
	if (msg) {
		out("<div class=m>");
		out_esc(msg);
		out("</div>");
	}
	out("<nav>");
	for (size_t i = 0; i < ARRAY_SIZE(tabs); i++) {
		out("<label for=t%u>%s</label>", (unsigned)i, tabs[i]);
	}
	out("</nav>");

	section(0);
	out("<div class=c><h2>Device</h2><table id=st></table></div>"
	    "<script>function e(s){return String(s).replace(/[&<>\"']/g,function(c){"
	    "return '&#'+c.charCodeAt(0)+';'})}var d=%s,u=d.uptime,r=Math.max(0,Math.min(100,2*(d.rssi+100))),"
	    "R=[['Device ID','%s'],['Firmware','%s'],['Network',e(d.ssid||'—')],"
	    "['Signal',d.ssid?d.rssi+' dBm<span class=bar><i style=width:'+r+'%%></i></span>':'—'],"
	    "['Channel',d.channel||'—'],['Address',e(d.ip||'—')],"
	    "['Uptime',(u>=86400?Math.floor(u/86400)+' d ':'')+(u>=3600?Math.floor(u%%86400/3600)"
	    "+' h ':'')+Math.floor(u%%3600/60)+' min'+(u<3600?' '+u%%60+' s':'')],"
	    "['Last reset',e(d.reset)],['Time',d.time?e(d.time):'not synced yet']];"
	    "if(d.temperature!=null)R.push(['Temperature',d.temperature+' °C'],"
	    "['Humidity',d.humidity+' %%']);"
	    "document.getElementById('st').innerHTML=R.map(function(x){return '<tr><td>'+x[0]+"
	    "'</td><td>'+x[1]+'</td></tr>'}).join('')</script>",
	    diag, app_device_id(), APP_VERSION_STRING);

	section(1);
	out("<div class=c><h2>Wi-Fi network</h2>");
	out_text("Network name (SSID)", "ssid", ssid, WIFI_SSID_MAX_LEN, NULL);
	out_pass("Password", "wpass", ssid[0], WIFI_PSK_MAX_LEN, false,
		 "WPA2, at least 8 characters. Empty: keep the stored one, or an open network.");
	out("</div>");

	section(2);
	out("<div class=c><h2>MQTT broker</h2><div class=g>");
	out_text("Host", "host", app_cfg.mqtt_host, sizeof(app_cfg.mqtt_host) - 1, NULL);
	out_num("Port", "port", app_cfg.mqtt_port, 1, 65535, NULL);
	out_text("User", "user", app_cfg.mqtt_user, sizeof(app_cfg.mqtt_user) - 1, NULL);
	out_pass("Password", "mpass", app_cfg.mqtt_pass[0], sizeof(app_cfg.mqtt_pass) - 1, false,
		 NULL);
	out("</div></div><div class=c><h2>Topics</h2>");
	out_text("Topic prefix", "prefix", app_cfg.topic_prefix, sizeof(app_cfg.topic_prefix) - 1,
		 "The device ID is appended: prefix/<id>/…");
	out_text("Home Assistant discovery prefix", "discovery", app_cfg.discovery_prefix,
		 sizeof(app_cfg.discovery_prefix) - 1, NULL);
	out("</div>");

	section(3);
	out("<div class=c><h2>Light</h2>");
	out_num("Maximum output (%)", "max_bri", app_cfg.led_max_pct, 1, 100,
		"Caps the LEDs; Home Assistant still shows 0-100 %.");
	size_t npins;
	const uint8_t *pins = led_pins(&npins);

	out("<label>Data pin<select name=led_pin>");
	for (size_t i = 0; i < npins; i++) {
		out("<option value=%u%s>GPIO%u%s</option>", pins[i],
		    pins[i] == app_cfg.led_pin ? " selected" : "", pins[i],
		    i == 0 ? ", board LED" : pins[i] == 22 ? ", strip connector" : "");
	}
	out("</select>");
	out_hint("Only this pin gets the data; the board LED stays dark on another.");
	out("</label>");
	out_num("Number of LEDs", "led_count", app_cfg.led_count, 1, LED_COUNT_MAX,
		"1 = a single LED, such as the board's. A strip: its length.");
	out_num("Default fade (ms)", "fade_ms", app_cfg.led_fade_ms, 0, 60000,
		"When a command gives no transition.");
	out_num("Effect speed (%)", "fx_speed", app_cfg.led_speed, LED_SPEED_MIN, LED_SPEED_MAX,
		"100 = normal. Sunrise and Sunset take 10 min at 100 %.");
	out("<label>Effect direction<select name=fx_reverse>"
	    "<option value=0%s>From the start</option><option value=1%s>From the end</option>"
	    "</select></label>",
	    app_cfg.led_reverse ? "" : " selected", app_cfg.led_reverse ? " selected" : "");
	out_policy("At power-on", "led_boot", app_cfg.led_boot);
	out("</div>");

	section(4);
	for (int i = 0; i < relay_count(); i++) {
		char name[24];

		out("<div class=c><h2>Relay %d</h2><div class=g>", i + 1);
		snprintf(name, sizeof(name), "relay%d_boot", i + 1);
		out_policy("At power-on", name, app_cfg.relay_boot[i]);
		snprintf(name, sizeof(name), "relay%d_auto", i + 1);
		out_num("Auto-off (s)", name, app_cfg.relay_auto_s[i], 0, 86400, "0 = never");
		out("</div></div>");
	}

	section(5);
	out("<div class=c><h2>Temperature and humidity</h2><p>%s</p><div class=g>",
	    climate_present() ? "SHT3x found." : "No SHT3x found at boot (I2C: SDA GPIO6, SCL "
						 "GPIO7, address 0x44 or 0x45).");
	out_num("Read every (s)", "th_interval", app_cfg.th_interval_s, TH_INTERVAL_MIN,
		TH_INTERVAL_MAX, NULL);
	out_tenths("Temperature offset (°C)", "t_offset", app_cfg.t_offset, TH_T_OFFSET_MAX,
		   "Added to the reading; a sensor near the board reads warm.");
	out_tenths("Humidity offset (%RH)", "h_offset", app_cfg.h_offset, TH_H_OFFSET_MAX, NULL);
	out("</div></div>");

	section(6);
	out("<div class=c><h2>Clock</h2><div class=g>");
	out_text("NTP server", "ntp", app_cfg.ntp_server, sizeof(app_cfg.ntp_server) - 1,
		 "Asked when the router offers none by DHCP. Empty: the router's only.");
	out("<label>Time zone<input name=tz list=tzs required maxlength=%u value=\"",
	    (unsigned)sizeof(app_cfg.tz) - 1);
	out_esc(app_cfg.tz);
	out("\"><datalist id=tzs>"
	    "<option value=\"CET-1CEST,M3.5.0,M10.5.0/3\">Central Europe (Warsaw, Berlin)"
	    "<option value=\"GMT0BST,M3.5.0/1,M10.5.0\">UK, Ireland"
	    "<option value=\"WET0WEST,M3.5.0/1,M10.5.0\">Western Europe (Lisbon)"
	    "<option value=\"EET-2EEST,M3.5.0/3,M10.5.0/4\">Eastern Europe (Kyiv, Helsinki)"
	    "<option value=\"UTC0\">UTC</datalist>");
	out_hint("POSIX TZ string; pick one or type your own.");
	out("</label></div></div>");

	section(7);
	out("<div class=c><h2>Firmware update</h2>");
	out_text("Image URL", "fw_url", app_cfg.fw_url, sizeof(app_cfg.fw_url) - 1,
		 "Plain http://, e.g. Home Assistant's /local/. Used by Install in Home Assistant.");
	out("</div>");

	section(8);
	out("<div class=c><h2>This page</h2>");
	out_pass("Admin password", "admin", admin_pass[0], sizeof(admin_pass) - 1, !admin_pass[0],
		 "User \"" ADMIN_USER "\", at least 8 characters. Sent unencrypted (HTTP) "
		 "on your network.");
	out("</div><div class=c><h2>HTTP API</h2><p>%s</p><div class=bt>"
	    "<button form=tk name=act value=token_new>New token</button>",
	    api_token[0] ? "On. The token was shown once, when made; a new one replaces it."
			 : "Off: make a token to turn it on.");
	if (api_token[0]) {
		out("<button form=tk class=b2 name=act value=token_off>Turn off</button>");
	}
	out("</div>");
	out_hint("Light over HTTP: <code>GET</code>/<code>POST /api/light</code> with "
		 "<code>Authorization: Bearer &lt;token&gt;</code>. The token is sent "
		 "unencrypted (HTTP) on your network.");
	out("</div></section>");

	/* Token buttons post their own form, so Enter in a field still saves. The
	 * open tab is in the address (#wifi), so a reload or a save comes back to it.
	 * A required field on a hidden tab: show its tab instead of a silent failure. */
	out("<div class=s><button>Save and restart</button></div></div></form>"
	    "<form id=tk method=post action=/save><input type=hidden name=csrf value=%s></form>"
	    "<script>var T=[", csrf);
	for (size_t i = 0; i < ARRAY_SIZE(tabs); i++) {
		out("%s'", i ? "," : "");
		for (const char *c = tabs[i]; *c; c++) {
			if ((*c | 0x20) >= 'a' && (*c | 0x20) <= 'z') {
				out("%c", *c | 0x20);
			}
		}
		out("'");
	}
	out("],R=document.querySelectorAll('input[name=_t]'),F=document.forms;"
	    "function go(i){R[i].checked=true;history.replaceState(null,'','#'+T[i]);"
	    "F[0].action=F[1].action='/save#'+T[i]}"
	    "R.forEach(function(r,i){r.addEventListener('change',function(){go(i)})});"
	    "var h=T.indexOf(location.hash.slice(1));if(h>=0)go(h);"
	    "document.querySelectorAll('section input').forEach(function(i){"
	    "i.addEventListener('invalid',function(){go(+i.closest('section').dataset.t)})})"
	    "</script></body></html>");
}

/*
 * After a save: on the home network the page asks /alive every 2 s until the
 * boot ID changes, then goes back to the form; after 30 s it says it takes
 * long, after 90 s to check the device. On the setup AP the phone loses the
 * device to the home network, so there it only says where to look.
 */
static void render_saved(bool setup)
{
	page_len = 0;
	out_head("zled · saved");
	out("<header><div class=w><h1>Saved</h1><p>Restarting…</p></div></header><div class=w>"
	    "<div class=c>");
	if (setup) {
		out("<p>The device restarts and joins your network. Then open "
		    "<b>http://zled-%s.local/</b> (or its address from your router), user "
		    "\"" ADMIN_USER "\".</p></div></div></body></html>",
		    app_device_id());
		return;
	}
	out("<p id=st>The device restarts; this page returns to the settings when it is "
	    "back.</p><p id=nt class=m hidden></p></div></div>"
	    "<script>var b='%s',t0=Date.now(),n=document.getElementById('nt');"
	    "function say(m,bad){n.textContent=m;n.className=bad?'m':'m ok';n.hidden=false}"
	    "function next(){var s=(Date.now()-t0)/1000;"
	    "if(s>90)say('No answer for over a minute and a half. Check the device: power, "
	    "Wi-Fi signal and the settings just saved. With a wrong Wi-Fi network it opens its "
	    "setup access point zled-%s.',1);"
	    "else if(s>30)say('Taking longer than usual: the device is joining Wi-Fi.',0);"
	    "setTimeout(poll,2000)}"
	    "function poll(){fetch('/alive',{cache:'no-store',signal:AbortSignal.timeout(3000)})"
	    ".then(function(r){return r.text()}).then(function(x){"
	    "if(x.trim()&&x.trim()!=b)location.href='/'+location.hash;else next()}).catch(next)}"
	    "setTimeout(poll,3000)</script></body></html>",
	    boot_id, app_device_id() + strlen(app_device_id()) - 6);
}

static void render_token(void)
{
	page_len = 0;
	out_head("zled · API token");
	out("<header><div class=w><h1>API token</h1><p>Shown only now</p></div></header>"
	    "<div class=w><div class=c>");
	if (!api_token[0]) {
		out("<p>The HTTP API is off.</p>");
	} else {
		out("<p>Copy it now; a new one replaces it.</p><p><code>%s</code></p>"
		    "<p><code>curl -H 'Authorization: Bearer %s' -d '{\"progress\":42}' "
		    "http://zled-%s.local/api/light</code></p>",
		    api_token, api_token, app_device_id());
	}
	out("<p><a href=/#access>Back</a></p></div></div></body></html>");
}

/* New API token (128 random bits), or none: stored, in use at once. */
static int token_action(bool make)
{
	char tok[sizeof(api_token)] = "";

	if (make) {
		uint8_t rnd[16];

		if (sys_csrand_get(rnd, sizeof(rnd))) {
			return -EIO;
		}
		for (size_t i = 0; i < sizeof(rnd); i++) {
			snprintf(&tok[2 * i], 3, "%02x", rnd[i]);
		}
	}
	int rc = make ? app_config_save("api_token", tok) : settings_delete("app/api_token");

	if (!rc) {
		memcpy(api_token, tok, sizeof(api_token));
		LOG_INF("API token %s", make ? "made" : "removed: API off");
	}
	return rc;
}

/* ---- form parsing ---- */

static int hexval(char c)
{
	return c >= '0' && c <= '9' ? c - '0' : (c | 0x20) >= 'a' && (c | 0x20) <= 'f'
				? (c | 0x20) - 'a' + 10 : -1;
}

/* Decode application/x-www-form-urlencoded in place. */
static void url_decode(char *s)
{
	char *d = s;

	for (; *s; s++) {
		if (*s == '+') {
			*d++ = ' ';
		} else if (*s == '%' && hexval(s[1]) >= 0 && hexval(s[2]) >= 0) {
			*d++ = (char)(hexval(s[1]) << 4 | hexval(s[2]));
			s += 2;
		} else {
			*d++ = *s;
		}
	}
	*d = '\0';
}

#define MAX_FIELDS 40
static struct field {
	const char *key;
	char *val;
} fields[MAX_FIELDS];
static int field_count;

static void parse_form(char *body)
{
	field_count = 0;
	for (char *tok = strtok(body, "&"); tok && field_count < MAX_FIELDS;
	     tok = strtok(NULL, "&")) {
		char *eq = strchr(tok, '=');

		if (!eq) {
			continue;
		}
		*eq = '\0';
		url_decode(tok);
		url_decode(eq + 1);
		fields[field_count++] = (struct field){tok, eq + 1};
	}
}

static const char *field(const char *key)
{
	for (int i = 0; i < field_count; i++) {
		if (!strcmp(fields[i].key, key)) {
			return fields[i].val;
		}
	}
	return NULL;
}

static bool num_ok(const char *s, uint32_t min, uint32_t max)
{
	char *end;
	unsigned long v;

	if (!s || !*s) {
		return false;
	}
	v = strtoul(s, &end, 10);
	return !*end && v >= min && v <= max;
}

static const char *str_check(const char *key, size_t max, bool required)
{
	const char *v = field(key);

	if (!v || (required && !*v)) {
		return "missing field";
	}
	return strlen(v) > max ? "value too long" : NULL;
}

/* Check every field; NULL when all fine, else a message for the user. */
static const char *validate(void)
{
	static char msg[64];
	const char *e;
	const char *wpass = field("wpass"), *admin = field("admin");
	int32_t tv;

#define CHECK(expr, what)                                                                         \
	do {                                                                                       \
		e = (expr);                                                                        \
		if (e) {                                                                           \
			snprintf(msg, sizeof(msg), "%s: %s", what, e);                             \
			return msg;                                                                \
		}                                                                                  \
	} while (0)

	CHECK(str_check("ssid", WIFI_SSID_MAX_LEN, true), "Wi-Fi network");
	CHECK(str_check("wpass", WIFI_PSK_MAX_LEN, false), "Wi-Fi password");
	CHECK(*wpass && strlen(wpass) < 8 ? "at least 8 characters" : NULL, "Wi-Fi password");
	CHECK(str_check("host", sizeof(app_cfg.mqtt_host) - 1, true), "MQTT host");
	CHECK(num_ok(field("port"), 1, 65535) ? NULL : "1-65535", "MQTT port");
	CHECK(str_check("user", sizeof(app_cfg.mqtt_user) - 1, false), "MQTT user");
	CHECK(str_check("mpass", sizeof(app_cfg.mqtt_pass) - 1, false), "MQTT password");
	CHECK(str_check("prefix", sizeof(app_cfg.topic_prefix) - 1, true), "Topic prefix");
	CHECK(str_check("discovery", sizeof(app_cfg.discovery_prefix) - 1, true),
	      "Discovery prefix");
	CHECK(num_ok(field("max_bri"), 1, 100) ? NULL : "1-100", "Maximum output");
	CHECK(num_ok(field("fade_ms"), 0, 60000) ? NULL : "0-60000", "Default fade");
	CHECK(num_ok(field("led_count"), 1, LED_COUNT_MAX) ? NULL : "1-300", "Number of LEDs");
	CHECK(num_ok(field("led_pin"), 0, 30) && led_pin_valid(atoi(field("led_pin")))
		      ? NULL : "not on the list", "Data pin");
	CHECK(num_ok(field("fx_speed"), LED_SPEED_MIN, LED_SPEED_MAX) ? NULL : "10-400",
	      "Effect speed");
	CHECK(num_ok(field("fx_reverse"), 0, 1) ? NULL : "invalid", "Effect direction");
	CHECK(num_ok(field("th_interval"), TH_INTERVAL_MIN, TH_INTERVAL_MAX) ? NULL : "10-3600",
	      "Read interval");
	CHECK(climate_parse_tenths(field("t_offset"), -TH_T_OFFSET_MAX, TH_T_OFFSET_MAX, &tv)
		      ? "-10.0 to 10.0"
		      : NULL,
	      "Temperature offset");
	CHECK(climate_parse_tenths(field("h_offset"), -TH_H_OFFSET_MAX, TH_H_OFFSET_MAX, &tv)
		      ? "-20.0 to 20.0"
		      : NULL,
	      "Humidity offset");
	CHECK(field("led_boot") && boot_policy_parse(field("led_boot")) >= 0 ? NULL : "invalid",
	      "Light at power-on");
	for (int i = 0; i < relay_count(); i++) {
		char key[24];

		snprintf(key, sizeof(key), "relay%d_boot", i + 1);
		CHECK(field(key) && boot_policy_parse(field(key)) >= 0 ? NULL : "invalid", key);
		snprintf(key, sizeof(key), "relay%d_auto", i + 1);
		CHECK(num_ok(field(key), 0, 86400) ? NULL : "0-86400", key);
	}
	CHECK(str_check("ntp", sizeof(app_cfg.ntp_server) - 1, false), "NTP server");
	CHECK(str_check("tz", sizeof(app_cfg.tz) - 1, true), "Time zone");
	CHECK(clock_tz_valid(field("tz")) ? NULL : "not a POSIX TZ string", "Time zone");
	CHECK(str_check("fw_url", sizeof(app_cfg.fw_url) - 1, false), "Image URL");
	CHECK(str_check("admin", sizeof(admin_pass) - 1, false), "Admin password");
	CHECK(!*admin && !admin_pass[0] ? "required" : NULL, "Admin password");
	CHECK(*admin && strlen(admin) < PASS_MIN ? "at least 8 characters" : NULL,
	      "Admin password");
#undef CHECK
	return NULL;
}

static int save_wifi(void)
{
	char cur[WIFI_SSID_MAX_LEN + 1];
	const char *ssid = field("ssid"), *pass = field("wpass");

	current_ssid(cur);
	if (!strcmp(cur, ssid) && !*pass) {
		return 0; /* same network, password kept */
	}
	/* One network: replace whatever is stored. */
	while (cur[0]) {
		wifi_credentials_delete_by_ssid(cur, strlen(cur));
		current_ssid(cur);
	}
	return wifi_credentials_set_personal(ssid, strlen(ssid),
					     *pass ? WIFI_SECURITY_TYPE_PSK
						   : WIFI_SECURITY_TYPE_NONE,
					     NULL, 0, pass, strlen(pass), 0, 0, 0);
}

static int save_all(void)
{
	static const char *const plain[] = {"host", "port", "user", "prefix", "discovery",
					    "max_bri", "fade_ms", "led_count", "led_pin", "fx_speed",
					    "fx_reverse",
					    "th_interval", "led_boot", "fw_url", "ntp", "tz"};
	int rc = save_wifi();
	int32_t t = 0, h = 0;

	for (size_t i = 0; i < ARRAY_SIZE(plain) && !rc; i++) {
		rc = app_config_save(plain[i], field(plain[i]));
	}
	for (int i = 0; i < relay_count() && !rc; i++) {
		char key[24];

		snprintf(key, sizeof(key), "relay%d_boot", i + 1);
		rc = app_config_save(key, field(key));
		snprintf(key, sizeof(key), "relay%d_auto", i + 1);
		rc = rc ?: app_config_save(key, field(key));
	}
	/* Offsets are stored in tenths: "-1.5" → "-15". */
	climate_parse_tenths(field("t_offset"), -TH_T_OFFSET_MAX, TH_T_OFFSET_MAX, &t);
	climate_parse_tenths(field("h_offset"), -TH_H_OFFSET_MAX, TH_H_OFFSET_MAX, &h);
	rc = rc ?: climate_set_offsets((int16_t)t, (int16_t)h);
	if (!rc && *field("mpass")) {
		rc = app_config_save("pass", field("mpass"));
	}
	if (!rc && *field("admin")) {
		rc = app_config_save("admin", field("admin"));
	}
	return rc;
}

static void reboot_handler(struct k_work *work)
{
	app_reboot("configuration saved");
}
static K_WORK_DELAYABLE_DEFINE(reboot_work, reboot_handler);

/* ---- access ---- */

HTTP_SERVER_REGISTER_HEADER_CAPTURE(capture_auth, "Authorization");
HTTP_SERVER_REGISTER_HEADER_CAPTURE(capture_host, "Host");
HTTP_SERVER_REGISTER_HEADER_CAPTURE(capture_origin, "Origin");
HTTP_SERVER_REGISTER_HEADER_CAPTURE(capture_referer, "Referer");

static const char *header(const struct http_request_ctx *req, const char *name)
{
	for (size_t i = 0; i < req->header_count; i++) {
		if (!strcasecmp(req->headers[i].name, name)) {
			return req->headers[i].value;
		}
	}
	return NULL;
}

/* A browser's POST names the page it came from (Origin, else Referer): it must
 * be this device as the browser addressed it (Host). Clients that send neither,
 * such as curl, are not browsers carrying someone's stored login. */
static bool same_origin(const struct http_request_ctx *req)
{
	const char *host = header(req, "Host");
	const char *from = header(req, "Origin");
	size_t n;

	if (req->headers_status == HTTP_HEADER_STATUS_DROPPED) {
		return false;
	}
	from = from ? from : header(req, "Referer");
	if (!from) {
		return true;
	}
	if (!host || strncasecmp(from, "http://", 7)) {
		return false;
	}
	from += 7;
	n = strcspn(from, "/");
	return n == strlen(host) && !strncasecmp(from, host, n);
}

static int fail_count;
static int64_t fail_until;

/* Constant-time compare, so the time taken says nothing about the password. */
static bool equal(const char *a, const char *b)
{
	size_t la = strlen(a), lb = strlen(b);
	uint8_t diff = la != lb;

	for (size_t i = 0; i < la; i++) {
		diff |= (uint8_t)(a[i] ^ b[i % MAX(lb, 1)]);
	}
	return !diff;
}

enum access { ACCESS_OK, ACCESS_ASK, ACCESS_OFF, ACCESS_PAUSED };

/* A client on the setup AP (192.168.4.0/24), not on the home network. */
static bool from_setup_ap(struct http_client_ctx *client)
{
	struct net_sockaddr_in peer;
	net_socklen_t len = sizeof(peer);

	if (zsock_getpeername(client->fd, (struct net_sockaddr *)&peer, &len) ||
	    peer.sin_family != NET_AF_INET) {
		return false;
	}
	return peer.sin_addr.s4_addr[0] == 192 && peer.sin_addr.s4_addr[1] == 168 &&
	       peer.sin_addr.s4_addr[2] == 4;
}

static enum access check_access(struct http_client_ctx *client,
				const struct http_request_ctx *req)
{
	if (provision_active() && from_setup_ap(client)) {
		return ACCESS_OK; /* setup mode: open on the AP, time-limited */
	}
	if (!admin_pass[0]) {
		return ACCESS_OFF;
	}
	if (k_uptime_get() < fail_until) {
		return ACCESS_PAUSED; /* too many wrong passwords: no guessing */
	}
	for (size_t i = 0; i < req->header_count; i++) {
		const char *v = req->headers[i].value;
		char cred[128];
		size_t n;

		if (strcasecmp(req->headers[i].name, "Authorization") || strncmp(v, "Basic ", 6)) {
			continue;
		}
		if (base64_decode(cred, sizeof(cred) - 1, &n, v + 6, strlen(v + 6))) {
			return ACCESS_ASK;
		}
		cred[n] = '\0';
		char *colon = strchr(cred, ':');

		if (colon) {
			*colon = '\0';
			bool ok = equal(cred, ADMIN_USER) & equal(colon + 1, admin_pass);

			memset(cred, 0, sizeof(cred));
			if (ok) {
				fail_count = 0;
				return ACCESS_OK;
			}
			if (++fail_count >= FAIL_MAX) {
				fail_count = 0;
				fail_until = k_uptime_get() + FAIL_PAUSE_MS;
				LOG_WRN("%d wrong logins: page paused for %d s", FAIL_MAX,
					FAIL_PAUSE_MS / 1000);
			}
			return ACCESS_ASK;
		}
	}
	return ACCESS_ASK;
}

static const struct http_header ask_hdr[] = {
	{.name = "WWW-Authenticate", .value = "Basic realm=\"zled\", charset=\"UTF-8\""},
};

/* Fill the response for a denied request; true when denied. */
static bool deny(enum access a, struct http_response_ctx *rsp)
{
	static const char off[] = "Set an admin password first: shell `web pass <password>`, "
				  "or a factory reset and setup mode.\n";

	if (a == ACCESS_OK) {
		return false;
	}
	if (a == ACCESS_ASK) {
		rsp->status = HTTP_401_UNAUTHORIZED;
		rsp->headers = ask_hdr;
		rsp->header_count = ARRAY_SIZE(ask_hdr);
		rsp->body = "Login required\n";
		rsp->body_len = strlen(rsp->body);
	} else if (a == ACCESS_PAUSED) {
		rsp->status = HTTP_429_TOO_MANY_REQUESTS;
		rsp->body = "Too many wrong passwords, try again in a minute\n";
		rsp->body_len = strlen(rsp->body);
	} else {
		rsp->status = HTTP_403_FORBIDDEN;
		rsp->body = off;
		rsp->body_len = sizeof(off) - 1;
	}
	rsp->final_chunk = true;
	return true;
}

static void send_page(struct http_response_ctx *rsp, enum http_status status)
{
	if (page_len >= sizeof(page) - 1) {
		LOG_WRN("page truncated, raise PAGE_MAX");
	}
	/* No framing (clickjacking), no caching of a page with settings. */
	static const struct http_header page_hdr[] = {
		{.name = "X-Frame-Options", .value = "DENY"},
		{.name = "Content-Security-Policy", .value = "frame-ancestors 'none'"},
		{.name = "Cache-Control", .value = "no-store"},
		{.name = "Referrer-Policy", .value = "same-origin"},
	};

	rsp->status = status;
	rsp->headers = page_hdr;
	rsp->header_count = ARRAY_SIZE(page_hdr);
	rsp->body = page;
	rsp->body_len = page_len;
	rsp->final_chunk = true;
}

/* ---- resources ---- */

static int form_cb(struct http_client_ctx *client, enum http_transaction_status status,
		   const struct http_request_ctx *req, struct http_response_ctx *rsp, void *ud)
{
	if (status != HTTP_SERVER_REQUEST_DATA_FINAL) {
		return 0;
	}
	if (!deny(check_access(client, req), rsp)) {
		render_form(NULL);
		send_page(rsp, HTTP_200_OK);
	}
	return 0;
}

static int save_cb(struct http_client_ctx *client, enum http_transaction_status status,
		   const struct http_request_ctx *req, struct http_response_ctx *rsp, void *ud)
{
	static char body[BODY_MAX + 1];
	static size_t len;
	static enum access access;
	static bool started, cross_site;
	const char *err;

	if (status == HTTP_SERVER_TRANSACTION_ABORTED ||
	    status == HTTP_SERVER_TRANSACTION_COMPLETE) {
		len = 0;
		started = false;
		return 0;
	}
	if (!started) {
		/* Headers come with the first piece only. */
		access = check_access(client, req);
		cross_site = !same_origin(req);
		started = true;
	}
	if (len + req->data_len > BODY_MAX) {
		len = BODY_MAX + 1; /* too large: remember, drop the rest */
	} else if (req->data_len) {
		memcpy(body + len, req->data, req->data_len);
		len += req->data_len;
	}
	if (status != HTTP_SERVER_REQUEST_DATA_FINAL) {
		return 0;
	}
	started = false;
	if (deny(access, rsp)) {
		len = 0;
		return 0;
	}
	if (len > BODY_MAX) {
		len = 0;
		render_form("Form too large");
		send_page(rsp, HTTP_413_PAYLOAD_TOO_LARGE);
		return 0;
	}
	body[len] = '\0';
	len = 0;
	parse_form(body);
	if (cross_site || !csrf[0] || !field("csrf") || !equal(field("csrf"), csrf)) {
		memset(body, 0, sizeof(body));
		LOG_WRN("save refused: %s", cross_site ? "posted from another site" : "stale form");
		render_form("Not saved: the form is old or came from another site. "
			    "Check the values and save again.");
		send_page(rsp, HTTP_403_FORBIDDEN);
		return 0;
	}
	/* Token buttons act on their own: nothing else is saved, no restart. */
	const char *act = field("act");

	if (act && (!strcmp(act, "token_new") || !strcmp(act, "token_off"))) {
		bool make = act[6] == 'n'; /* before the wipe: act points into body */

		memset(body, 0, sizeof(body));
		if (token_action(make)) {
			render_form("Storing the token failed");
			send_page(rsp, HTTP_500_INTERNAL_SERVER_ERROR);
		} else {
			render_token();
			send_page(rsp, HTTP_200_OK);
		}
		return 0;
	}
	err = validate();
	if (!err && save_all()) {
		err = "storing failed, nothing restarted";
	}
	memset(body, 0, sizeof(body)); /* passwords */
	if (err) {
		render_form(err);
		send_page(rsp, HTTP_400_BAD_REQUEST);
		return 0;
	}
	LOG_INF("configuration saved from the web page, restarting");
	render_saved(provision_active() && from_setup_ap(client));
	send_page(rsp, HTTP_200_OK);
	k_work_reschedule(&reboot_work, K_SECONDS(2));
	return 0;
}

/* ---- HTTP API ---- */

#define API_BODY_MAX 512

static int api_fail_count;
static int64_t api_fail_until;

static const struct http_header api_hdr[] = {
	{.name = "Cache-Control", .value = "no-store"},
};
static const struct http_header api_ask_hdr[] = {
	{.name = "WWW-Authenticate", .value = "Bearer realm=\"zled\""},
};

/* 0 when the request carries the API token, else the HTTP status to answer. */
static enum http_status api_check(struct http_client_ctx *client,
				  const struct http_request_ctx *req)
{
	const char *v = header(req, "Authorization");

	if (provision_active() && from_setup_ap(client)) {
		return HTTP_403_FORBIDDEN;
	}
	if (!api_token[0]) {
		return HTTP_403_FORBIDDEN;
	}
	if (k_uptime_get() < api_fail_until) {
		return HTTP_429_TOO_MANY_REQUESTS;
	}
	if (v && !strncasecmp(v, "Bearer ", 7) && equal(v + 7, api_token)) {
		api_fail_count = 0;
		return 0;
	}
	if (v && ++api_fail_count >= FAIL_MAX) {
		api_fail_count = 0;
		api_fail_until = k_uptime_get() + FAIL_PAUSE_MS;
		LOG_WRN("%d wrong API tokens: API paused for %d s", FAIL_MAX,
			FAIL_PAUSE_MS / 1000);
	}
	return HTTP_401_UNAUTHORIZED;
}

static void api_reply(struct http_response_ctx *rsp, enum http_status status, const char *err)
{
	if (err) {
		snprintf(page, sizeof(page), "{\"error\":\"%s\"}\n", err);
	} else {
		int n = light_json_state(page, sizeof(page) - 1);

		page[n] = '\n';
		page[n + 1] = '\0';
	}
	rsp->status = status;
	rsp->headers = status == HTTP_401_UNAUTHORIZED ? api_ask_hdr : api_hdr;
	rsp->header_count = 1;
	rsp->body = page;
	rsp->body_len = strlen(page);
	rsp->final_chunk = true;
}

static int api_light_cb(struct http_client_ctx *client, enum http_transaction_status status,
			const struct http_request_ctx *req, struct http_response_ctx *rsp,
			void *ud)
{
	static char body[API_BODY_MAX + 1];
	static size_t len;
	static enum http_status denied;
	static bool started;

	if (status == HTTP_SERVER_TRANSACTION_ABORTED ||
	    status == HTTP_SERVER_TRANSACTION_COMPLETE) {
		len = 0;
		started = false;
		return 0;
	}
	if (!started) {
		denied = api_check(client, req); /* headers come with the first piece */
		started = true;
	}
	if (len + req->data_len > API_BODY_MAX) {
		len = API_BODY_MAX + 1;
	} else if (req->data_len) {
		memcpy(body + len, req->data, req->data_len);
		len += req->data_len;
	}
	if (status != HTTP_SERVER_REQUEST_DATA_FINAL) {
		return 0;
	}
	started = false;
	size_t n = len;

	len = 0;
	if (denied == HTTP_401_UNAUTHORIZED) {
		api_reply(rsp, denied, "API token required: Authorization: Bearer <token>");
	} else if (denied == HTTP_429_TOO_MANY_REQUESTS) {
		api_reply(rsp, denied, "too many wrong tokens, try again in a minute");
	} else if (denied) {
		api_reply(rsp, denied, "API off: make a token on the Access tab");
	} else if (client->method == HTTP_GET) {
		api_reply(rsp, HTTP_200_OK, NULL);
	} else if (n > API_BODY_MAX) {
		api_reply(rsp, HTTP_413_PAYLOAD_TOO_LARGE, "body too large");
	} else {
		const char *err;

		body[n] = '\0';
		if (light_json_apply(body, n, &err)) {
			api_reply(rsp, HTTP_400_BAD_REQUEST, err);
		} else {
			api_reply(rsp, HTTP_200_OK, NULL);
		}
	}
	return 0;
}

static int alive_cb(struct http_client_ctx *client, enum http_transaction_status status,
		    const struct http_request_ctx *req, struct http_response_ctx *rsp, void *ud)
{
	if (status != HTTP_SERVER_REQUEST_DATA_FINAL) {
		return 0;
	}
	rsp->status = HTTP_200_OK;
	rsp->headers = api_hdr; /* no-store */
	rsp->header_count = 1;
	rsp->body = boot_id;
	rsp->body_len = strlen(boot_id);
	rsp->final_chunk = true;
	return 0;
}

/* Anything else: in setup mode send phones' connectivity checks to the page. */
static int other_cb(struct http_client_ctx *client, enum http_transaction_status status,
		    const struct http_request_ctx *req, struct http_response_ctx *rsp, void *ud)
{
	static const struct http_header to_page[] = {
		{.name = "Location", .value = AP_URL},
	};
	static const struct http_header to_root[] = {
		{.name = "Location", .value = "/"},
	};

	if (status != HTTP_SERVER_REQUEST_DATA_FINAL) {
		return 0;
	}
	rsp->status = HTTP_302_FOUND;
	rsp->headers = provision_active() && from_setup_ap(client) ? to_page : to_root;
	rsp->header_count = 1;
	rsp->final_chunk = true;
	return 0;
}

static struct http_resource_detail_dynamic form_detail = {
	.common = {.type = HTTP_RESOURCE_TYPE_DYNAMIC,
		   .bitmask_of_supported_http_methods = BIT(HTTP_GET),
		   .content_type = "text/html; charset=utf-8"},
	.cb = form_cb,
};
static struct http_resource_detail_dynamic save_detail = {
	.common = {.type = HTTP_RESOURCE_TYPE_DYNAMIC,
		   .bitmask_of_supported_http_methods = BIT(HTTP_POST),
		   .content_type = "text/html; charset=utf-8"},
	.cb = save_cb,
};
static struct http_resource_detail_dynamic api_light_detail = {
	.common = {.type = HTTP_RESOURCE_TYPE_DYNAMIC,
		   .bitmask_of_supported_http_methods = BIT(HTTP_GET) | BIT(HTTP_POST),
		   .content_type = "application/json"},
	.cb = api_light_cb,
};
static struct http_resource_detail_dynamic alive_detail = {
	.common = {.type = HTTP_RESOURCE_TYPE_DYNAMIC,
		   .bitmask_of_supported_http_methods = BIT(HTTP_GET),
		   .content_type = "text/plain"},
	.cb = alive_cb,
};
static struct http_resource_detail_dynamic other_detail = {
	.common = {.type = HTTP_RESOURCE_TYPE_DYNAMIC,
		   .bitmask_of_supported_http_methods = BIT(HTTP_GET) | BIT(HTTP_POST) |
							BIT(HTTP_HEAD),
		   .content_type = "text/plain"},
	.cb = other_cb,
};

static uint16_t http_port = 80;
HTTP_SERVICE_DEFINE(zled_http, NULL, &http_port, 2, 2, NULL, &other_detail.common, NULL);
HTTP_RESOURCE_DEFINE(form_res, zled_http, "/", &form_detail);
HTTP_RESOURCE_DEFINE(save_res, zled_http, "/save", &save_detail);
HTTP_RESOURCE_DEFINE(api_light_res, zled_http, "/api/light", &api_light_detail);
HTTP_RESOURCE_DEFINE(alive_res, zled_http, "/alive", &alive_detail);

int web_start(void)
{
	uint8_t rnd[16];
	int rc = sys_csrand_get(rnd, sizeof(rnd));

	for (size_t i = 0; i < sizeof(rnd); i++) {
		snprintf(&csrf[2 * i], 3, "%02x", rnd[i]);
	}
	if (rc) {
		LOG_ERR("no random token (%d): saving is off", rc);
		csrf[0] = '\0'; /* the save check refuses an empty token */
	}
	snprintf(boot_id, sizeof(boot_id), "%08x%08x", sys_rand32_get(), k_cycle_get_32());
	rc = http_server_start();

	if (rc) {
		LOG_ERR("http server: %d", rc);
	} else if (!provision_active() && !admin_pass[0]) {
		LOG_INF("config page off until an admin password is set: web pass <password>");
	}
	return rc;
}

/* ---- shell ---- */

static int cmd_web_pass(const struct shell *sh, size_t argc, char **argv)
{
	if (strlen(argv[1]) < PASS_MIN || strlen(argv[1]) >= sizeof(admin_pass)) {
		shell_error(sh, "8-%u characters", (unsigned)sizeof(admin_pass) - 1);
		return -EINVAL;
	}
	int rc = app_config_save("admin", argv[1]);

	if (!rc) {
		web_set_admin(argv[1]);
		shell_print(sh, "admin password set; page at http://<device>/ user " ADMIN_USER);
	}
	return rc;
}

static int cmd_web(const struct shell *sh, size_t argc, char **argv)
{
	shell_print(sh, "config page: %s", provision_active() ? "open to the setup AP (192.168.4.x), else as below"
					   : admin_pass[0]    ? "on, password protected"
							      : "off (no admin password)");
	return 0;
}

static int cmd_web_setup(const struct shell *sh, size_t argc, char **argv)
{
	int rc = provision_start();

	if (!rc) {
		shell_print(sh, "setup mode on; it ends with a reboot after 15 min or a save");
	}
	return rc;
}

static int cmd_web_token(const struct shell *sh, size_t argc, char **argv)
{
	if (argc == 2) {
		bool make = !strcmp(argv[1], "new");

		if (!make && strcmp(argv[1], "off")) {
			shell_error(sh, "use new or off");
			return -EINVAL;
		}
		int rc = token_action(make);

		if (rc) {
			shell_error(sh, "failed: %d", rc);
			return rc;
		}
		if (make) {
			shell_print(sh, "API token (shown once): %s", api_token);
			return 0;
		}
	}
	shell_print(sh, "HTTP API %s", api_token[0] ? "on" : "off");
	return 0;
}

SHELL_STATIC_SUBCMD_SET_CREATE(web_cmds,
	SHELL_CMD(setup, NULL, "Open the setup access point now (settings kept)", cmd_web_setup),
	SHELL_CMD_ARG(pass, NULL, "Set the admin password: web pass <password>", cmd_web_pass,
		      2, 0),
	SHELL_CMD_ARG(token, NULL, "HTTP API token: token [new|off]", cmd_web_token, 1, 1),
	SHELL_SUBCMD_SET_END);
SHELL_CMD_REGISTER(web, &web_cmds, "Configuration web page", cmd_web);
