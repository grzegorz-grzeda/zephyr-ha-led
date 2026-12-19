/* SPDX-License-Identifier: Apache-2.0 */
/*
 * zled on the Configuration page of the Node core: the Identify button on the Status tab, and
 * the light's HTTP API at /api/light (API token from the Access tab):
 *	GET  /api/light   the light as JSON (light_json.c)
 *	POST /api/light   a command, the same JSON as MQTT <base>/set; replies the new state
 * No kernel or driver calls of its own: tests/unit builds it.
 */
#include <errno.h>
#include <string.h>
#include <zephyr/sys/util.h>
#include <node/web.h>

#include "app.h"

void node_app_web_status(struct node_html *out)
{
	node_html_printf(out, "<div class=bt><button form=tk class=b2 name=act value=identify>"
			      "Identify</button></div><small>Blinks the LEDs white for 2 s, to find "
			      "this board. Nothing is saved.</small>");
}

/* Nothing is saved, no restart; 204: the browser stays on the page as it is. */
static int identify(void)
{
	led_identify();
	return 204;
}
NODE_WEB_ACTION_DEFINE(zled_identify, "identify", identify);

static int light_api(const struct node_api_req *req, struct node_html *out, const char **err)
{
	static char buf[NODE_API_BODY_MAX + 1]; /* the command, parsed in place; then the reply */

	if (req->method == HTTP_POST) {
		size_t len = MIN(req->body_len, sizeof(buf) - 1);

		memcpy(buf, req->body, len);
		buf[len] = '\0';
		if (light_json_apply(buf, len, err)) {
			return 400;
		}
	}
	if (light_json_state(buf, sizeof(buf)) < 0) {
		return 500;
	}
	node_html_printf(out, "%s", buf);
	return 200;
}
NODE_API_DEFINE(zled_api_light, "/api/light", BIT(HTTP_GET) | BIT(HTTP_POST), light_api);
