<!-- SPDX-License-Identifier: CC-BY-NC-4.0 -->
# Anonymous play counts

The web game sends a few anonymous counts so we can see roughly how it is played: how many books
are shelved and read, which rooms are unlocked, and so on. Nothing in them says who is playing.

## What is sent

About every five minutes of play, and when the page closes, the game sends one small batch to
`https://manuscriptmastery.app/api/m`:

| Field   | What it is |
|---------|------------|
| `v`     | the game's version, e.g. `0.1.18` |
| `visit` | how a game began since the last batch: `new`, `continue` or `ngplus` (or empty) |
| `s`     | books shelved by this player since the last batch |
| `r`     | books (and notes) opened to read since the last batch |
| `h`     | hints used since the last batch |
| `f`     | `1` if an ending was reached |
| `ng`    | `1` if New Game Plus was begun |
| `u`     | the ids of rooms unlocked since the last batch, e.g. `["keepers-bedroom"]` |
| `t`     | only when the page closes: time played this visit, in buckets of minutes (`0-5`, `5-15`, `15-30`, `30-60`, `60-120`, `120+`) |

That is all. **No IDs, no cookies, no stored IP addresses, no device, browser, graphics or input
details, no country, no free text.** The counts are kept in memory only and never written to the
player's device. In co-op, the rooms, hints and endings of the shared house are counted by the host
alone, so they count once.

Only release builds send anything (the version must look like `v1.2.3`); dev and test builds,
and any copy served from somewhere else, send nothing to the live site (the address is relative:
another server just answers 404).

## Where it goes

`deploy/web/api.js`, the site Worker's only code. It runs for `/api/*` alone
(`runWorkerFirst` in `deploy/web/cloudflare.config.ts`); every game file is still a static asset
that runs no code. It reads the request body only (never the IP address, cookies, `request.cf` or
other headers besides the body's length), checks every field against the table above, drops
anything else without a word, and writes Workers Analytics Engine data points to the dataset
`mm_play`:

- a **batch** point: index `batch`; blob1 `batch`, blob2 version, blob3 visit, blob4 time bucket;
  double1 shelved, double2 read, double3 hints, double4 finished, double5 New Game Plus;
- a **room** point per room unlocked: index `room`; blob1 `room`, blob2 version, blob3 room id;
  double1 `1`.

Analytics Engine keeps data for three months. Cost: the Workers Paid plan includes 10 million data
points and 1 million queries a month, and an `/api/m` request is one Worker request (10 million a
month included). A busy month here is a few tens of thousands.

## Reading the numbers

With the `cf` CLI signed in to the account (`cf auth login`; reading needs Account Analytics Read):

```sh
cf analytics-engine sql query --body "SELECT blob2 AS version, SUM(_sample_interval * double1) AS shelved, SUM(_sample_interval * double2) AS read, SUM(_sample_interval * double3) AS hints, SUM(_sample_interval * double4) AS endings, SUM(_sample_interval * double5) AS ngplus FROM mm_play WHERE blob1 = 'batch' AND timestamp > NOW() - INTERVAL '7' DAY GROUP BY version ORDER BY version"
```

Rooms unlocked (last 30 days):

```sh
cf analytics-engine sql query --body "SELECT blob3 AS room, SUM(_sample_interval) AS unlocks FROM mm_play WHERE blob1 = 'room' AND timestamp > NOW() - INTERVAL '30' DAY GROUP BY room ORDER BY unlocks DESC"
```

Games begun, and how long visits last:

```sh
cf analytics-engine sql query --body "SELECT blob3 AS visit, SUM(_sample_interval) AS n FROM mm_play WHERE blob1 = 'batch' AND blob3 != '' AND timestamp > NOW() - INTERVAL '7' DAY GROUP BY visit"
cf analytics-engine sql query --body "SELECT blob4 AS minutes, SUM(_sample_interval) AS visits FROM mm_play WHERE blob1 = 'batch' AND blob4 != '' AND timestamp > NOW() - INTERVAL '7' DAY GROUP BY minutes"
```

Books shelved per day:

```sh
cf analytics-engine sql query --body "SELECT toStartOfDay(timestamp) AS day, SUM(_sample_interval * double1) AS shelved, SUM(_sample_interval * double2) AS read FROM mm_play WHERE blob1 = 'batch' GROUP BY day ORDER BY day"
```

The same SQL works against the HTTP API
(`POST https://api.cloudflare.com/client/v4/accounts/<account id>/analytics_engine/sql`, with an
API token that has Account Analytics Read).

## Caveats

- The counts are rough: a batch can be lost when a tab is killed, a closed laptop may never send
  its last one, and anyone could post made-up numbers (every field is bounded, so not very many).
- "Read" counts each opening, so a book read twice counts twice.
- A visit's time is the time spent in a game on that page, not on the title screen.
