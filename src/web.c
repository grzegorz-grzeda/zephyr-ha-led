/* SPDX-License-Identifier: Apache-2.0 */
/*
 * Configuration page on port 80: every setting under app/ plus the Wi-Fi
 * network. In setup mode (provision.c) it is open and is the captive portal;
 * on the home network it needs the admin password (HTTP Basic, user "admin")
 * and stays off until one is set. Passwords are write-only: an empty field
 * keeps the stored value. Saving validates everything first, stores, reboots.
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
#include <zephyr/sys/base64.h>
#include <zephyr/sys/reboot.h>

#include "app.h"

LOG_MODULE_REGISTER(web, LOG_LEVEL_INF);

#define ADMIN_USER    "admin"
#define PASS_MIN      8
#define BODY_MAX      1536
#define PAGE_MAX      8192
#define AP_URL        "http://192.168.4.1/"

static char admin_pass[64];

/* ---- stored admin password: app/admin (config.c hands it over) ---- */

void web_set_admin(const char *pass)
{
	strncpy(admin_pass, pass, sizeof(admin_pass) - 1);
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

static void out_text(const char *label, const char *name, const char *val, int max)
{
	out("<label>%s<input name=%s maxlength=%d value=\"", label, name, max);
	out_esc(val);
	out("\"></label>");
}

static void out_num(const char *label, const char *name, uint32_t val, uint32_t min, uint32_t max)
{
	out("<label>%s<input type=number name=%s min=%u max=%u value=%u></label>", label, name,
	    min, max, val);
}

static void out_pass(const char *label, const char *name, bool set, int max, bool required)
{
	out("<label>%s<input type=password name=%s maxlength=%d placeholder=\"%s\"%s></label>",
	    label, name, max, set ? "unchanged" : "not set", required ? " required" : "");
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

static void render_form(const char *msg)
{
	char ssid[WIFI_SSID_MAX_LEN + 1];
	bool setup = provision_active();

	current_ssid(ssid);
	page_len = 0;
	out("<!DOCTYPE html><html><head><meta charset=utf-8>"
	    "<meta name=viewport content=\"width=device-width,initial-scale=1\">"
	    "<title>zled %s</title><style>"
	    "body{font-family:sans-serif;max-width:32em;margin:auto;padding:1em}"
	    "fieldset{margin:1em 0;border:1px solid #ccc;border-radius:6px}"
	    "label{display:block;margin:.5em 0}"
	    "input,select{display:block;width:100%%;box-sizing:border-box;padding:.4em}"
	    "button{padding:.6em 2em;font-size:1em}.e{color:#b00}"
	    "</style></head><body><h1>zled %s</h1><p>Firmware %s%s</p>",
	    app_device_id(), app_device_id(), APP_VERSION_STRING,
	    setup ? ", setup mode" : "");
	if (msg) {
		out("<p class=e>");
		out_esc(msg);
		out("</p>");
	}
	out("<form method=post action=/save><fieldset><legend>Wi-Fi</legend>");
	out_text("Network (SSID)", "ssid", ssid, WIFI_SSID_MAX_LEN);
	out_pass("Password", "wpass", ssid[0], WIFI_PSK_MAX_LEN, false);
	out("</fieldset><fieldset><legend>MQTT broker</legend>");
	out_text("Host", "host", app_cfg.mqtt_host, sizeof(app_cfg.mqtt_host) - 1);
	out_num("Port", "port", app_cfg.mqtt_port, 1, 65535);
	out_text("User", "user", app_cfg.mqtt_user, sizeof(app_cfg.mqtt_user) - 1);
	out_pass("Password", "mpass", app_cfg.mqtt_pass[0], sizeof(app_cfg.mqtt_pass) - 1, false);
	out_text("Topic prefix", "prefix", app_cfg.topic_prefix, sizeof(app_cfg.topic_prefix) - 1);
	out_text("Discovery prefix", "discovery", app_cfg.discovery_prefix,
		 sizeof(app_cfg.discovery_prefix) - 1);
	out("</fieldset><fieldset><legend>Light</legend>");
	out_num("Maximum output (%)", "max_bri", app_cfg.led_max_pct, 1, 100);
	out_num("Default fade (ms)", "fade_ms", app_cfg.led_fade_ms, 0, 60000);
	out_policy("At power-on", "led_boot", app_cfg.led_boot);
	out("</fieldset>");
	for (int i = 0; i < relay_count(); i++) {
		char name[24], label[32];

		out("<fieldset><legend>Relay %d</legend>", i + 1);
		snprintf(name, sizeof(name), "relay%d_boot", i + 1);
		out_policy("At power-on", name, app_cfg.relay_boot[i]);
		snprintf(name, sizeof(name), "relay%d_auto", i + 1);
		snprintf(label, sizeof(label), "Auto-off (s, 0 = never)");
		out_num(label, name, app_cfg.relay_auto_s[i], 0, 86400);
		out("</fieldset>");
	}
	out("<fieldset><legend>Firmware update</legend>");
	out_text("Image URL (http://)", "fw_url", app_cfg.fw_url, sizeof(app_cfg.fw_url) - 1);
	out("</fieldset><fieldset><legend>This page</legend>");
	out_pass("Admin password (user \"" ADMIN_USER "\", min. 8 characters)", "admin",
		 admin_pass[0], sizeof(admin_pass) - 1, !admin_pass[0]);
	out("</fieldset><button>Save and restart</button></form></body></html>");
}

static void render_saved(void)
{
	page_len = 0;
	out("<!DOCTYPE html><html><head><meta charset=utf-8>"
	    "<meta name=viewport content=\"width=device-width,initial-scale=1\">"
	    "<title>zled</title></head><body style=\"font-family:sans-serif\">"
	    "<h1>Saved</h1><p>The device restarts and joins your network. "
	    "Then open <b>http://zled-%s.local/</b> (or its address from your router), "
	    "user \"" ADMIN_USER "\".</p></body></html>",
	    app_device_id());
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

#define MAX_FIELDS 32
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
	CHECK(field("led_boot") && boot_policy_parse(field("led_boot")) >= 0 ? NULL : "invalid",
	      "Light at power-on");
	for (int i = 0; i < relay_count(); i++) {
		char key[24];

		snprintf(key, sizeof(key), "relay%d_boot", i + 1);
		CHECK(field(key) && boot_policy_parse(field(key)) >= 0 ? NULL : "invalid", key);
		snprintf(key, sizeof(key), "relay%d_auto", i + 1);
		CHECK(num_ok(field(key), 0, 86400) ? NULL : "0-86400", key);
	}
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
					    "max_bri", "fade_ms", "led_boot", "fw_url"};
	int rc = save_wifi();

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
	sys_reboot(SYS_REBOOT_COLD);
}
static K_WORK_DELAYABLE_DEFINE(reboot_work, reboot_handler);

/* ---- access ---- */

HTTP_SERVER_REGISTER_HEADER_CAPTURE(capture_auth, "Authorization");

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

enum access { ACCESS_OK, ACCESS_ASK, ACCESS_OFF };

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
			return ok ? ACCESS_OK : ACCESS_ASK;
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
	rsp->status = status;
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
	static bool started;
	const char *err;

	if (status == HTTP_SERVER_TRANSACTION_ABORTED ||
	    status == HTTP_SERVER_TRANSACTION_COMPLETE) {
		len = 0;
		started = false;
		return 0;
	}
	if (!started) {
		access = check_access(client, req); /* headers come with the first piece only */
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
	render_saved();
	send_page(rsp, HTTP_200_OK);
	k_work_reschedule(&reboot_work, K_SECONDS(2));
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

int web_start(void)
{
	int rc = http_server_start();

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

SHELL_STATIC_SUBCMD_SET_CREATE(web_cmds,
	SHELL_CMD(setup, NULL, "Open the setup access point now (settings kept)", cmd_web_setup),
	SHELL_CMD_ARG(pass, NULL, "Set the admin password: web pass <password>", cmd_web_pass,
		      2, 0),
	SHELL_SUBCMD_SET_END);
SHELL_CMD_REGISTER(web, &web_cmds, "Configuration web page", cmd_web);
