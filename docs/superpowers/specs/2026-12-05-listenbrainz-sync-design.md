# ListenBrainz Sync — Design

Date: 2026-12-05

## Goal

Pull the user's listens from ListenBrainz into **imported plays**, replacing last.fm as the
source of external plays (last.fm now needs a pro-licensed API key). New listens are synced at
startup and periodically; the history is walked backwards slowly, one page at a time.

## Background / constraints

- ListenBrainz has no per-artist or per-track listen query (unlike last.fm's
  `user.getTrackScrobbles`). The only listen endpoint is
  `GET /1/user/{user}/listens` with `min_ts` **or** `max_ts` (not both) and `count` (max 1000),
  returning listens newest first.
- ListenBrainz's docs endorse that endpoint for "recent listens, bounded queries, and incremental
  updates" and ask clients not to paginate whole histories (recommending the export API). We walk
  the history anyway but very gently: **one 1000-listen page per 50 tracks played**, with a
  compliant User-Agent, 1 request/second minimum spacing, and full back-off on rate limits.
  Users wanting their history faster can use Import plays with a ListenBrainz export.
- Reading public listens needs no authentication. Token support is deferred.

## Decisions

| Topic | Decision |
|---|---|
| History | Walk back through `/listens` with `max_ts`, one page per 50 tracks started |
| Storage | Imported plays (`addImportedPlays`, same-second dedupe) — no new list or fields |
| New-listen cadence | At startup (after library init) and every 25 tracks started |
| 50-track counter | Persisted across restarts; 25-track counter resets per session |
| Auth | Username only |
| UI | New "ListenBrainz" preferences page under Enhanced Playback Statistics |

## Settings page: "ListenBrainz"

Child of the Enhanced Playback Statistics page (`IDD_LISTENBRAINZ_PREFERENCES`,
`src/ListenBrainzPreferences.cpp`):

- **Enable ListenBrainz sync** checkbox (default off) and **ListenBrainz username** edit. Nothing
  is requested unless enabled with a non-empty username (`PlaycountConfig::ListenBrainzAvailable()`).
- Status (read-only text, refreshed when the page opens): "Newest listen synced: <date>" and
  "History synced back to: <date>" / "History: complete" / "not started"; plus the last error,
  if any (e.g. user not found, rate limited until <time>).
- **Reset history position** button: clears the history position and complete flag so the walk
  restarts from the newest synced listen (for ListenBrainz-side edits/backdated imports).

Persisted config (trailing fields after `LastfmApiKey`, same optional-read pattern):
`ListenBrainzEnabled` (bool), `ListenBrainzUsername` (string), `LbNewestSynced` (int64 Unix s,
0 = never), `LbHistoryPosition` (int64 Unix s, 0 = not started), `LbHistoryComplete` (bool),
`LbTracksSinceHistoryPage` (uint32). Changing the username resets the sync state.

## Triggers

| Trigger | Action |
|---|---|
| `init_stages::after_library_init` | new listens |
| Every 25 tracks started (`on_playback_new_track`, session counter) | new listens |
| Every 50 tracks started (persisted counter) | one history page, unless complete or not started |

Only one sync task at a time; a trigger firing while one runs is skipped (counter still resets).
Tasks run on `simple_thread_pool`.

## Request logic (pure, unit-tested: `ListenBrainzSync.{h,cpp}`)

State: `{ newestSynced, historyPosition, historyComplete }`.

**New listens**
1. If `newestSynced == 0` (first sync): request newest page (no `min_ts`/`max_ts`,
   `count=1000`). Set `newestSynced` = newest listen time, `historyPosition` = oldest listen time
   (or mark history complete if the page is empty or not full).
2. Otherwise request `min_ts=newestSynced`. If the page is full (1000), more may exist between
   `newestSynced` and this page: request `max_ts=<oldest received>` pages until a page reaches
   `newestSynced` or is not full, at most **10 pages** per sync. Listens at or below
   `newestSynced` are ignored. Afterwards `newestSynced` = newest listen received (unchanged if
   none). If the 10-page cap is hit, `newestSynced` is set to the newest received and the gap is
   logged (it is then covered by the history walk only if older than the history position —
   acceptable; documented).

**History page**
- Request `max_ts=historyPosition`. Set `historyPosition` = oldest listen received. An empty
  page marks `historyComplete`.

A pure planner exposes "next request" (params) and "apply page result" (new state, done?) so the
state machine is tested without network.

## HTTP client (`ListenBrainzClient`)

- `https://api.listenbrainz.org/1/user/{url-encoded user}/listens?...`
- Header `User-Agent: foo_enhanced_playcount/<COMPONENT_VERSION> ( https://github.com/kbuffington/foo_enhanced_playcount )`.
- At least 1 s between requests (process-wide).
- Response headers via `http_reply` (queried from the response file): honour
  `X-RateLimit-Remaining` / `X-RateLimit-Reset-In`; on HTTP 429, pause all ListenBrainz requests
  until the reset time. If `run_ex` throws for non-2xx, map the status from the exception/reply.
- 404 → "user not found": stop syncing until the username changes (status shows it).
- Network errors → give up this sync; next trigger retries.
- Each page parsed with ImportCore's ListenBrainz listen-object parser (payload.listens[]), so MBID
  handling matches imports.

## Matching and storage

- Extract the library index + matching from `Import.cpp` into reusable
  `ListenMatcher.{h,cpp}` (MBID first, then name keys via field mappings; album when Compare Album
  is on and the listen has one). Import and sync both use it.
- Build the index only when a sync fetched at least one listen.
- Matched listens → `addImportedPlays` per hash; changed hashes → `dispatch_refresh` on the
  imported index (main thread).
- Unmatched: counted; first 10 per sync logged as `ListenBrainz sync: no library match for ...`.

## Out of scope

User tokens, export API, Libre.fm client (slots in beside `ListenBrainzClient` later), "Sync now".

## Testing

- Unit (standalone): parsing a `/listens` JSON payload; planner transitions — first sync (full,
  partial, empty page), incremental with no new listens, gap fill across pages incl. 10-page cap,
  listens at/below `newestSynced` ignored, history page advance, empty page → complete; username
  change resets state.
- Manual: enable with a real username; check console request log (User-Agent, 1 req/s), status
  text, `%imported_play_count%` on recent tracks; debug-build override of the 50-track interval to
  watch the history walk.
