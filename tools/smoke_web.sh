#!/usr/bin/env bash
# SPDX-License-Identifier: CC-BY-NC-4.0
# Smoke check of the deployed web game (docs/hosting.md).
#
#   tools/smoke_web.sh <base url> <bundle dir>
#
# Checks, against the live site, that it serves THIS bundle:
#   - "/" answers 200 with the browser gate: it goes on to play.html, and carries the
#     supported-browsers splash (#bliss-unsupported, "supported browsers") and the game's title;
#   - play.html answers 200 (after Cloudflare's redirect of /play.html to /play) with the game itself (the shipped page, titled Manuscript Mastery, with
#     the bundle's BLISS_BUILD_ID), not an engine or editor page;
#   - no editor or engine page answers (editor.html, game.html);
#   - the packs' directory (data/dir-<hash>.json) answers 200 with the bundle's own bytes;
#   - every pack answers GET 200 with the bundle's Content-Length (read from the response
#     headers only: curl stops before the body; Workers static assets send no length on HEAD);
#   - one pack is asked for a Range: Workers static assets always answer 200 with the whole file
#     (Cloudflare documents this, and the deploy stays script-free), so 200 is expected and the
#     engine loads whole packs; 206 is fine too; any other code fails;
#   - the _headers rules are in effect (X-Content-Type-Options: nosniff);
#   - no COOP/COEP header is sent (the engine uses no threads and needs none);
#   - on the custom domain: www.<domain> answers a permanent redirect to the apex (a warning
#     only, until the redirect rule exists).
# A fresh deploy can take a moment to reach every edge, so the first check retries for 2 minutes.
# Page text is matched with here-strings, not `printf | grep -q`: with pipefail, grep -q quitting
# early kills printf with SIGPIPE and the check fails on a page that does match.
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
  got_id=$(grep -o 'window.BLISS_BUILD_ID = "[^"]*"' <<<"$page" | head -1 | cut -d'"' -f2 || true)
  [ "$got_id" = "$want_id" ] && break
  sleep 5
done
[ "$got_id" = "$want_id" ] || bad "play.html serves build id '${got_id:-none}', expected '$want_id'"
grep -q 'window.BLISS_SHIPPED = 1' <<<"$page" || bad "play.html is not the shipped game page (no BLISS_SHIPPED)"
grep -q '<title>Manuscript Mastery</title>' <<<"$page" || bad "play.html is not titled Manuscript Mastery"
gate=$(curl -fsSL --max-time 20 "$base/" || true)
grep -q 'window.BLISS_GATE = ' <<<"$gate" || bad "/ is not the browser gate (no BLISS_GATE)"
grep -q '"play":"play.html"' <<<"$gate" || bad "/ does not go on to play.html"
grep -q 'id="bliss-unsupported"' <<<"$gate" || bad "/ has no supported-browsers splash"
grep -q 'supported browsers' <<<"$gate" || bad "/ has no supported-browsers splash text"
grep -q '<title>Manuscript Mastery</title>' <<<"$gate" || bad "/ is not titled Manuscript Mastery"
for p in editor.html game.html index.html/editor.html; do
  code=$(curl -sL --max-time 20 -o /dev/null -w '%{http_code}' "$base/$p")   # after any trailing-slash redirect
  [ "$code" = "404" ] || bad "/$p answered $code (only the game ships)"
done

headers=$(curl -fsSL --max-time 20 -D - -o /dev/null "$base/" || true)
grep -qi '^x-content-type-options: *nosniff' <<<"$headers" || bad "_headers not in effect (no X-Content-Type-Options)"
grep -qiE '^cross-origin-(opener|embedder)-policy:' <<<"$headers" && bad "a COOP/COEP header is sent"

if [ -d "$bundle/data" ]; then
  dir=$(cd "$bundle" && ls data/dir-*.json 2>/dev/null | head -1 || true)
  if [ -z "$dir" ]; then bad "the bundle has no data/dir-<hash>.json"
  else
    tmp=$(mktemp)
    code=$(curl -sS --max-time 30 -o "$tmp" -w '%{http_code}' "$base/$dir" 2>/dev/null || true)
    if [ "$code" != 200 ]; then bad "$dir: HTTP ${code:-no answer}"
    elif ! cmp -s "$tmp" "$bundle/$dir"; then bad "$dir: HTTP 200, but not the bundle's bytes"; fi
    rm -f "$tmp"
  fi
  first=""
  for f in "$bundle"/data/*.pack; do
    rel="data/$(basename "$f")"
    want=$(wc -c < "$f" | tr -d ' ')
    # GET, stopped by --max-filesize once the headers say how long the body is (curl exits 63)
    read -r code got < <(curl -sS --max-time 30 -D - -o /dev/null --max-filesize 1 "$base/$rel" 2>/dev/null \
            | tr -d '\r' | awk '/^HTTP\//{c=$2; n="none"} tolower($1)=="content-length:"{n=$2} END{print (c?c:"none"), (n?n:"none")}') || true
    if [ "$code" != 200 ]; then
      # a host that keeps files by their content can hold a bad copy of one: export.pack_salt (bliss/docs/shipping.md)
      bad "$rel: HTTP $code, Content-Length $got (expected 200, $want)"
    elif [ "$got" != "$want" ]; then bad "$rel: HTTP 200, Content-Length $got, expected $want"; fi
    [ -n "$first" ] || first="$rel"
  done
  if [ -n "$first" ]; then
    code=$(curl -s --max-time 60 -o /dev/null -w '%{http_code}' -H 'Range: bytes=0-99' "$base/$first" || true)
    case "$code" in
      200|206) say "note: $first answers a Range request with $code (200 = whole packs, expected on this host)" ;;
      *) bad "$first: a Range request answered $code" ;;
    esac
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
