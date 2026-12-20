#!/usr/bin/env bash
# SPDX-License-Identifier: CC-BY-NC-4.0
# Smoke check of the deployed web game (docs/hosting.md).
#
#   tools/smoke_web.sh <base url> <bundle dir> [--version ID] [--first-load] [--sizes-only] [--wait SECONDS]
#
#   --version ID    check this Worker version, at 0% of the traffic: each request carries
#                   Cloudflare-Workers-Version-Overrides (needs WORKER_NAME, and the version must be
#                   in the current deployment). Players still get the other version.
#   --first-load    the short check: the first-load packs, not every pack, and every other file
#   --sizes-only    files by status and length, not content (the bundle was rebuilt since the deploy)
#   --wait SECONDS  how long to keep asking for what is not right yet (default 900)
#
# Checks, against the live site, that it serves THIS bundle. What is expected always comes from the
# bundle on disk, never from the site: while a deployment spreads, one answer can be one version's and
# the next the other's. Every check is retried.
#   - play.html is this build: its project_commit and BLISS_BUILD_ID are the bundle's. First, because
#     for some seconds after a deployment changes the version before it still answers;
#   - every file of the bundle answers 200 with the bundle's bytes (tools/smoke_files.py). Only the
#     files that are wrong are asked for again: for some minutes after an upload Cloudflare can answer
#     500 with an empty body for a few fresh files;
#   - "/" is the browser gate: it goes on to play.html, and carries the supported-browsers splash
#     (#bliss-unsupported, "supported browsers") and the game's title;
#   - play.html (Cloudflare redirects /play.html to /play) is the shipped game page, titled
#     Manuscript Mastery, not an engine or editor page;
#   - no editor or engine page answers (editor.html, game.html);
#   - one pack is asked for a Range: Workers static assets always answer 200 with the whole file
#     (Cloudflare documents this, and the deploy stays script-free), so 200 is expected and the
#     engine loads whole packs; 206 is fine too; any other code fails;
#   - the _headers rules are in effect (X-Content-Type-Options: nosniff);
#   - no COOP/COEP header is sent (the engine uses no threads and needs none);
#   - /api/m (the anonymous play counts, docs/metrics.md) answers a POST with 204; the body sent is
#     "{}", which api.js refuses, so the check writes nothing;
#   - on the custom domain: www.<domain> answers a permanent redirect to the apex (a warning only).
# Page text is matched with here-strings, not `printf | grep -q`: with pipefail, grep -q quitting
# early kills printf with SIGPIPE and the check fails on a page that does match.
# Exit 0 = pass, 1 = fail. Prints what failed.
set -euo pipefail
usage='usage: smoke_web.sh <base url> <bundle dir> [--version ID] [--first-load] [--sizes-only] [--wait SECONDS]'
base="${1:?$usage}"
bundle="${2:?$usage}"
shift 2
version="" wait_s=900 files_args=()
while [ $# -gt 0 ]; do
  case "$1" in
    --version) version="${2:?$usage}"; shift 2 ;;
    --wait) wait_s="${2:?$usage}"; shift 2 ;;
    --first-load|--sizes-only) files_args+=("$1"); shift ;;
    *) echo "$usage"; exit 1 ;;
  esac
done
base="${base%/}"
case "$base" in
  https://*|http://127.0.0.1:*) ;;   # (127.0.0.1: a local test of this script)
  *) echo "FAIL the base url must be https:// (the game is HTTPS only): $base"; exit 1 ;;
esac
retry_s="${SMOKE_RETRY_S:-20}"
say() { printf '%s\n' "$*"; }
wrong=()
bad() { wrong+=("$*"); }

hdr=()
if [ -n "$version" ]; then
  override="${WORKER_NAME:?--version needs WORKER_NAME}=\"$version\""
  hdr=(-H "Cloudflare-Workers-Version-Overrides: $override")
  files_args+=(--version-header "$override")
fi
get() { curl -sS --max-time 30 ${hdr[@]+"${hdr[@]}"} "$@"; }
build_of() { { grep -o 'window.BLISS_BUILD_ID = "[^"]*"' <<<"$1" || true; } | head -1 | cut -d'"' -f2; }
commit_of() { { grep -o '"project_commit":"[^"]*"' <<<"$1" || true; } | head -1 | cut -d'"' -f4; }

want_page=$(cat "$bundle/play.html")
want_id=$(build_of "$want_page")
want_commit=$(commit_of "$want_page")
[ -n "$want_id" ] || { say "FAIL the bundle's play.html has no BLISS_BUILD_ID"; exit 1; }
[ -n "$want_commit" ] || { say "FAIL the bundle's play.html has no project_commit"; exit 1; }

# 1. the right build answers
deadline=$(( SECONDS + wait_s ))
last=""
while :; do
  page=$(get -L -w '\n%{http_code}' "$base/play.html?smoke=$RANDOM" || true)
  code="${page##*$'\n'}"
  got_id=$(build_of "$page"); got_commit=$(commit_of "$page")
  [ "$code" = 200 ] && [ "$got_id" = "$want_id" ] && [ "$got_commit" = "$want_commit" ] && break
  now="play.html: status ${code:-none}, commit ${got_commit:-none}, build id ${got_id:-none}; waiting for commit $want_commit, build id $want_id"
  [ "$now" = "$last" ] || say "  $now"
  last="$now"
  if [ "$SECONDS" -ge "$deadline" ]; then say "FAIL $base does not serve this build after $wait_s s"; exit 1; fi
  sleep 5
done
grep -q 'window.BLISS_SHIPPED = 1' <<<"$page" || { say "FAIL play.html is not the shipped game page (no BLISS_SHIPPED)"; exit 1; }
grep -q '<title>Manuscript Mastery</title>' <<<"$page" || { say "FAIL play.html is not titled Manuscript Mastery"; exit 1; }
say "play.html is commit $want_commit${version:+ (version $version)}"

# 2. every file is right
left=$(( deadline - SECONDS )); [ "$left" -ge 30 ] || left=30
python3 -I "$(dirname "$0")/smoke_files.py" "$base" "$bundle" --wait "$left" --every "$retry_s" \
  ${files_args[@]+"${files_args[@]}"} || { say "FAIL the site does not serve every file"; exit 1; }

# 3. the pages and headers. Asked again too: while a deployment spreads, one answer can be a 500 or
# come from the other version, and after the switch to 100% one such answer must not undo a release.
range_note=""
check_pages() {
  wrong=()
  local gate headers code p
  gate=$(get -fL "$base/" || true)
  grep -q 'window.BLISS_GATE = ' <<<"$gate" || bad "/ is not the browser gate (no BLISS_GATE)"
  grep -q '"play":"play.html"' <<<"$gate" || bad "/ does not go on to play.html"
  grep -q 'id="bliss-unsupported"' <<<"$gate" || bad "/ has no supported-browsers splash"
  grep -q 'supported browsers' <<<"$gate" || bad "/ has no supported-browsers splash text"
  grep -q '<title>Manuscript Mastery</title>' <<<"$gate" || bad "/ is not titled Manuscript Mastery"
  for p in editor.html game.html index.html/editor.html; do
    code=$(get -L -o /dev/null -w '%{http_code}' "$base/$p" || true)   # after any trailing-slash redirect
    [ "$code" = "404" ] || bad "/$p answered $code (only the game ships)"
  done

  headers=$(get -fL -D - -o /dev/null "$base/" || true)
  grep -qi '^x-content-type-options: *nosniff' <<<"$headers" || bad "_headers not in effect (no X-Content-Type-Options)"
  grep -qiE '^cross-origin-(opener|embedder)-policy:' <<<"$headers" && bad "a COOP/COEP header is sent"
  code=$(get -o /dev/null -w '%{http_code}' -X POST -H 'Content-Type: text/plain' --data '{}' "$base/api/m" || true)
  [ "$code" = "204" ] || bad "/api/m answered a POST with $code (want 204: docs/metrics.md)"

  local f first=""
  for f in "$bundle"/data/*.pack; do [ ! -f "$f" ] || first="data/$(basename "$f")"; break; done
  if [ -n "$first" ]; then
    code=$(get --max-time 60 -o /dev/null -w '%{http_code}' -H 'Range: bytes=0-99' "$base/$first" || true)
    case "$code" in
      200|206) range_note="note: $first answers a Range request with $code (200 = whole packs, expected on this host)" ;;
      *) bad "$first: a Range request answered $code" ;;
    esac
  fi
}
left=$(( deadline - SECONDS )); [ "$left" -ge 60 ] || left=60
pages_end=$(( SECONDS + left )); last=""
while :; do
  check_pages
  [ "${#wrong[@]}" -gt 0 ] || break
  now="${wrong[*]}"
  [ "$now" = "$last" ] || printf '  not right yet: %s\n' "${wrong[@]}"
  last="$now"
  if [ $(( SECONDS + retry_s )) -gt "$pages_end" ]; then printf 'FAIL %s\n' "${wrong[@]}"; exit 1; fi
  sleep "$retry_s"
done
[ -z "$range_note" ] || say "$range_note"

host="${base#http*://}"; host="${host%%/*}"
case "$host" in
  *.workers.dev|www.*|127.0.0.1:*) ;;
  *) loc=$(curl -s --max-time 20 -o /dev/null -w '%{http_code} %{redirect_url}' "https://www.$host/smoke-path?q=1" || true)
     case "$loc" in
       "301 https://$host/smoke-path?q=1"|"308 https://$host/smoke-path?q=1") ;;
       *) say "WARN www.$host does not redirect to https://$host/ (got: ${loc:-no answer})" ;;
     esac ;;
esac

say "ok: $base serves commit $want_commit, build $want_id${version:+ as version $version}"
