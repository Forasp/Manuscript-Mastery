#!/usr/bin/env bash
# SPDX-License-Identifier: CC-BY-NC-4.0
# Smoke check of the deployed web game (docs/hosting.md).
#
#   tools/smoke_web.sh <base url> <bundle dir>
#
# Checks, against the live site, that it serves THIS bundle:
#   - index.html answers 200 and carries the bundle's BLISS_BUILD_ID;
#   - data/dir.json answers 200 and parses;
#   - every pack answers HEAD 200 with the bundle's Content-Length;
#   - one pack answers a Range request with 206 (room-by-room loading reads packs by Range);
#   - the _headers rules are in effect (X-Content-Type-Options: nosniff);
#   - no COOP/COEP header is sent (the engine uses no threads and needs none);
#   - on the custom domain: www.<domain> answers a permanent redirect to the apex (a warning
#     only, until the redirect rule exists).
# A fresh deploy can take a moment to reach every edge, so the first check retries for 2 minutes.
# Exit 0 = pass, 1 = fail. Prints what failed.
set -euo pipefail
base="${1:?usage: smoke_web.sh <base url> <bundle dir>}"
bundle="${2:?usage: smoke_web.sh <base url> <bundle dir>}"
base="${base%/}"
case "$base" in https://*) ;; *) echo "FAIL the base url must be https:// (the game is HTTPS only): $base"; exit 1 ;; esac
fail=0
say() { printf '%s\n' "$*"; }
bad() { say "FAIL $*"; fail=1; }

want_id=$(grep -o 'window.BLISS_BUILD_ID = "[^"]*"' "$bundle/index.html" | head -1 | cut -d'"' -f2)
[ -n "$want_id" ] || { say "FAIL the bundle's index.html has no BLISS_BUILD_ID"; exit 1; }

got_id=""
for _ in $(seq 1 24); do
  page=$(curl -fsS --max-time 20 "$base/?smoke=$RANDOM" || true)
  got_id=$(printf '%s' "$page" | grep -o 'window.BLISS_BUILD_ID = "[^"]*"' | head -1 | cut -d'"' -f2 || true)
  [ "$got_id" = "$want_id" ] && break
  sleep 5
done
[ "$got_id" = "$want_id" ] || bad "index.html serves build id '${got_id:-none}', expected '$want_id'"

headers=$(curl -fsS --max-time 20 -D - -o /dev/null "$base/" || true)
printf '%s' "$headers" | grep -qi '^x-content-type-options: *nosniff' || bad "_headers not in effect (no X-Content-Type-Options)"
printf '%s' "$headers" | grep -qiE '^cross-origin-(opener|embedder)-policy:' && bad "a COOP/COEP header is sent"

if [ -f "$bundle/data/dir.json" ]; then
  curl -fsS --max-time 30 "$base/data/dir.json" | python3 -c 'import json,sys; json.load(sys.stdin)' \
    || bad "data/dir.json does not answer or does not parse"
  first=""
  for f in "$bundle"/data/*.pack; do
    rel="data/$(basename "$f")"
    want=$(wc -c < "$f" | tr -d ' ')
    got=$(curl -fsSI --max-time 30 "$base/$rel" | tr -d '\r' | awk 'tolower($1)=="content-length:"{print $2}' | tail -1 || true)
    [ "$got" = "$want" ] || bad "$rel: Content-Length '${got:-none}', expected $want"
    [ -n "$first" ] || first="$rel"
  done
  if [ -n "$first" ]; then
    code=$(curl -s --max-time 30 -o /dev/null -w '%{http_code}' -H 'Range: bytes=0-99' "$base/$first")
    [ "$code" = "206" ] || bad "$first: a Range request answered $code, not 206 (packs would load whole)"
  fi
fi

host="${base#https://}"; host="${host%%/*}"
case "$host" in
  *.workers.dev|www.*) ;;
  *) loc=$(curl -s --max-time 20 -o /dev/null -w '%{http_code} %{redirect_url}' "https://www.$host/smoke-path?q=1" || true)
     case "$loc" in
       "301 https://$host/smoke-path?q=1"|"308 https://$host/smoke-path?q=1") ;;
       *) say "WARN www.$host does not redirect to https://$host/ (got: ${loc:-no answer})" ;;
     esac ;;
esac

[ "$fail" = 0 ] && say "ok: $base serves build $want_id"
exit "$fail"
