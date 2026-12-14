#!/usr/bin/env bash
# SPDX-License-Identifier: CC-BY-NC-4.0
# Smoke check of the deployed web game (docs/hosting.md).
#
#   tools/smoke_web.sh <base url> <bundle dir>
#
# Checks, against the live site, that it serves THIS bundle:
#   - "/" answers 200 with the browser gate: it goes on to play.html, and carries the
#     supported-browsers splash (#bliss-unsupported, "supported browsers") and the game's title;
#   - play.html answers 200 with the game itself (the shipped page, titled Manuscript Mastery, with
#     the bundle's BLISS_BUILD_ID), not an engine or editor page;
#   - no editor or engine page answers (editor.html, game.html);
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

want_id=$(grep -o 'window.BLISS_BUILD_ID = "[^"]*"' "$bundle/play.html" | head -1 | cut -d'"' -f2)
[ -n "$want_id" ] || { say "FAIL the bundle's play.html has no BLISS_BUILD_ID"; exit 1; }

got_id=""
for _ in $(seq 1 24); do
  page=$(curl -fsSL --max-time 20 "$base/play.html?smoke=$RANDOM" || true)
  got_id=$(printf '%s' "$page" | grep -o 'window.BLISS_BUILD_ID = "[^"]*"' | head -1 | cut -d'"' -f2 || true)
  [ "$got_id" = "$want_id" ] && break
  sleep 5
done
[ "$got_id" = "$want_id" ] || bad "play.html serves build id '${got_id:-none}', expected '$want_id'"
printf '%s' "$page" | grep -q 'window.BLISS_SHIPPED = 1' || bad "play.html is not the shipped game page (no BLISS_SHIPPED)"
printf '%s' "$page" | grep -q '<title>Manuscript Mastery</title>' || bad "play.html is not titled Manuscript Mastery"
gate=$(curl -fsSL --max-time 20 "$base/" || true)
printf '%s' "$gate" | grep -q 'window.BLISS_GATE = ' || bad "/ is not the browser gate (no BLISS_GATE)"
printf '%s' "$gate" | grep -q '"play":"play.html"' || bad "/ does not go on to play.html"
printf '%s' "$gate" | grep -q 'id="bliss-unsupported"' || bad "/ has no supported-browsers splash"
printf '%s' "$gate" | grep -q 'supported browsers' || bad "/ has no supported-browsers splash text"
printf '%s' "$gate" | grep -q '<title>Manuscript Mastery</title>' || bad "/ is not titled Manuscript Mastery"
for p in editor.html game.html index.html/editor.html; do
  code=$(curl -sL --max-time 20 -o /dev/null -w '%{http_code}' "$base/$p")   # after any trailing-slash redirect
  [ "$code" = "404" ] || bad "/$p answered $code (only the game ships)"
done

headers=$(curl -fsSL --max-time 20 -D - -o /dev/null "$base/" || true)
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
