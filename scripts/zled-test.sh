#!/usr/bin/env bash
# SPDX-License-Identifier: Apache-2.0
#
# Try the HTTP API (/api/light) of one device: state, a wrong token (401), a bad
# command (400), a progress bar 0-100 %, pass (green) and fail (red), then off.
#
#   read -rs ZLED_TOKEN && export ZLED_TOKEN   # the token from the Access tab
#   scripts/zled-test.sh [host]                # default zled-404cca57c89c.local
#
# The token comes from the environment, so it stays out of the shell history.
set -u
HOST=${1:-zled-404cca57c89c.local}
URL="http://$HOST/api/light"
: "${ZLED_TOKEN:?set ZLED_TOKEN first: read -rs ZLED_TOKEN; export ZLED_TOKEN}"

zled() { # zled ['<json>']: GET without, POST with; prints the answer and the HTTP code
	curl -s -m 5 -w '  [%{http_code}]\n' -H "Authorization: Bearer $ZLED_TOKEN" ${1:+-d "$1"} "$URL"
}

echo "== state";             zled
echo "== wrong token (401)"; curl -s -m 5 -w '  [%{http_code}]\n' -H 'Authorization: Bearer nope' "$URL"
echo "== bad command (400)"; zled '{"progress":120}'

echo "== progress bar, blue"
zled '{"progress":0,"color":{"r":0,"g":80,"b":255}}' >/dev/null
for p in 5 12.5 25 40 55 70 85 95 99; do
	printf '%5s%%  ' "$p"; zled "{\"progress\":$p}"
	sleep 1
done
echo "   (at 99 % the last LED pulses: not done yet)"; sleep 3
echo "== done";  zled '{"progress":100}'; sleep 3
echo "== pass";  zled '{"effect":"None","color":{"r":0,"g":255,"b":0}}'; sleep 3
echo "== fail";  zled '{"effect":"Breathe","color":{"r":255,"g":0,"b":0}}'; sleep 4
echo "== off";   zled '{"state":"OFF"}'
