# ListenBrainz Sync Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Sync the user's ListenBrainz listens into imported plays: new listens at startup and
every 25 tracks, and a slow history walk (one 1000-listen page per 50 tracks, counter persisted).

**Architecture:** A pure, unit-tested planner/state machine and `/listens` payload parser
(`ListenBrainzSync.{h,cpp}`, no fb2k deps) decides requests and applies results. An fb2k-side
`ListenBrainzClient` does HTTP (User-Agent, 1 req/s, rate limits). Matching is extracted from
`Import.cpp` into a shared `ListenMatcher`. Sync tasks run on `simple_thread_pool`, triggered from
the init-stage callback and the play callback. Settings live on a new "ListenBrainz" prefs page.

**Tech Stack:** C++20, foobar2000 SDK 2026-10-01 (target API 80), RapidJSON, standalone `cl`
tests via `tests/run_tests.bat`.

Spec: `docs/superpowers/specs/2026-12-05-listenbrainz-sync-design.md`
Branch: `listenbrainz-sync` (from `master` at 5.5.0b3).

---

## Working notes (read first)

**Build** (Git Bash):
```
"/c/Program Files/Microsoft Visual Studio/2022/Community/MSBuild/Current/Bin/MSBuild.exe" \
  src/foo_enhanced_playcount.sln -p:Configuration=Release -p:Platform=x64 -m -v:minimal -nologo
```
Configurations: Debug|Release × x86|x64 (no more "FB2K" solution configs). Verify all four build
with no warnings from `src/` before committing a task (SDK warnings are pre-existing; filter
`foobar2000-SDK\\.*warning`).

**Tests:** `cmd //c "tests\\run_tests.bat"` builds and runs `ExportCoreTests` and
`ImportCoreTests` (standalone cl, C++17, no fb2k). Add new pure tests to a new
`tests/ListenBrainzSyncTests.cpp` and add it to `run_tests.bat` (pattern: compile with
`..\src\<files>.cpp build\miniz_impl.obj`, then run the exe; keep `|| exit /b 1`).

**Post-build copies:** Debug|x64 and Release|x64 copy the DLL into the user's portable foobar2000
profile (`D:\Source\foobar2000-2.0x64_portable\profile\user-components-x64\...`); Release also
into `component\` and `pdbs\`. If foobar2000 is running (or a debugger is attached) the copy
fails with `MSB3073` or the Debug link fails with `LNK1201` — the code still compiled; tell the
user to close foobar2000 and rebuild. The user tests with the **Debug x64** build (it has the
debug-only "Export last.fm scrobbles" menu command), so build Debug x64 last.

**Editing gotchas:**
- Shell heredocs mangle `\t`/`\n`/`\\` inside Python strings. Put edit scripts in a file under
  the scratchpad (or use the Edit tool) instead of inline heredocs.
- `.rc`, `.vcxproj(.filters)`, `.sln` and most `src/*.cpp` are CRLF (some with UTF-8 BOM).
  Preserve BOM and line endings when editing programmatically (read bytes, normalize to `\n`,
  replace, restore `\r\n`/BOM). Assert each replacement matches exactly once.
- Dialog geometry is in dialog units; 1 vertical DLU ≈ 1.6 px at 100%.
- Adding files: add `<ClCompile>`/`<ClInclude>` to both `src/foo_enhanced_playcount.vcxproj` and
  `.vcxproj.filters` (Source Files / Header Files filters).
- SDK submodule git commands need `git -c safe.directory=D:/Source/foo_enhanced_playcount/foobar2000-SDK`.

**Git conventions:** commit per task on the branch; `git restore pdbs` before committing (pdbs are
only committed with version bumps). Commit messages end with the Co-Authored-By trailer. Don't
push or merge to master unless the user asks.

**Existing code to reuse:**
- `importer::parseListenBrainzJsonl` / `readListenBrainzListen` (anon namespace in
  `src/ImportCore.cpp`) parse ListenBrainz listen objects (`listened_at`, `track_metadata`,
  MBID from `mbid_mapping` then `additional_info`), with plausibility checks
  (`exporter::kEarliestPlausibleListen`, `kFutureToleranceSeconds`).
- `Import.cpp`'s `import_task` contains the library index (`LibraryIndex`: byName, byNameAlbum,
  byMbid, allHashes; `matchText` = `pfc::stringToLower` + `normalizeMatchText`) and `match()`.
- `ImportedPlays.{h,cpp}`: `getImportedPlays`, `setImportedPlays`, `addImportedPlays` (mutexed,
  same-second dedupe), `guid_foo_enhanced_playcount_imported_index`.
- `PlayedTimes.cpp`: `my_play_callback` (`on_playback_new_track` counters, `pullingRecentScrobbles`
  guard), `simple_thread_pool::instance().enqueue(task)`, `clientByGUID(guid_foo_enhanced_playcount_index)`.
- `callbacks.cpp`: `init_stages::after_library_init` already calls `updateRecentScrobblesThreaded(true)`.
- `PlaycountConfig.cpp` `SetData`: trailing optional fields after `UnusedBool4` use a `more` flag
  (`readOptionalFormat`, then `LastfmApiKey` string). Append new fields after `LastfmApiKey`
  (write in `get_data_raw`, read with the same `more`/try-catch pattern).
- Prefs pages: `ExportPreferences.cpp` / `ImportPreferences.cpp` pattern (`preferences_page_impl`,
  parent `guid_preferences_page`, `fb2k::CCoreDarkModeHooks`, new GUID per page).
- HTTP: `static_api_ptr_t<http_client>` → `create_request("GET")`, `add_header(...)`,
  `run_ex(url, abort)` returns `file::ptr`; query `http_reply` from it for `get_status()` /
  `get_http_header()`. Check whether `run_ex` throws on 4xx/5xx and handle both.

## File map

| File | Responsibility |
|---|---|
| `src/ListenBrainzSync.h/.cpp` (new, pure) | `SyncState`, request planning, applying pages, `/listens` payload parsing |
| `tests/ListenBrainzSyncTests.cpp` (new) | planner + payload tests |
| `src/ImportCore.h/.cpp` | expose a listen-object parser usable on `payload.listens[]` values |
| `src/ListenMatcher.h/.cpp` (new) | library index + match, extracted from `Import.cpp` |
| `src/Import.cpp` | use `ListenMatcher` |
| `src/ListenBrainzClient.h/.cpp` (new) | HTTP GET with UA, spacing, rate limits, status mapping |
| `src/ListenBrainz.h/.cpp` (new) | sync tasks (new listens / history page), triggers API, status text |
| `src/PlaycountConfig.h/.cpp` | LB fields + `ListenBrainzAvailable()` |
| `src/callbacks.cpp`, `src/PlayedTimes.cpp` | startup + 25/50-track triggers |
| `src/ListenBrainzPreferences.cpp`, `resource.h`, `.rc` (new dialog) | settings page |
| project files | new sources |

## Tasks

### Task 1: Pure planner + payload parser (TDD)
- [ ] Tests: payload parse (`{"payload":{"count":N,"listens":[...]}}`, malformed → error);
      first sync (full/partial/empty page → newest, history position, complete);
      incremental with nothing new; gap fill across pages; 10-page cap; listens <= newestSynced
      ignored; history page advance; empty history page → complete; username change resets.
- [ ] Implement `ListenBrainzSync.{h,cpp}` (+ ImportCore listen-object helper). Tests pass. Commit.

### Task 2: Config
- [ ] Fields `ListenBrainzEnabled`, `ListenBrainzUsername`, `LbNewestSynced`, `LbHistoryPosition`,
      `LbHistoryComplete`, `LbTracksSinceHistoryPage` (trailing, optional read);
      `ListenBrainzAvailable()`. Build. Commit.

### Task 3: Extract ListenMatcher
- [ ] Move index/match from `Import.cpp` into `ListenMatcher`; Import uses it; behaviour
      unchanged. Build all configs; tests. Commit.

### Task 4: ListenBrainzClient
- [ ] GET `https://api.listenbrainz.org/1/user/{user}/listens?...` with User-Agent
      `foo_enhanced_playcount/<ver> ( https://github.com/kbuffington/foo_enhanced_playcount )`,
      >= 1 s spacing, rate-limit headers, 429 pause, 404 → user-not-found, errors → abort sync.
      Build. Commit.

### Task 5: Sync tasks + triggers
- [ ] New-listens task (first sync / incremental + gap fill), history-page task; single-flight
      guard; match → `addImportedPlays` → refresh; status/last error for the page; startup trigger,
      25-track session counter, 50-track persisted counter (debug-build override for testing).
      Build. Commit.

### Task 6: Preferences page
- [ ] "ListenBrainz" page: enable, username, status lines, Reset history position. Build all
      configs (Debug x64 last). Commit.

### Task 7: Manual verification (user)
- [ ] Enable with the user's ListenBrainz username; console shows requests (UA, spacing); status
      updates; `%imported_play_count%` grows on recently played tracks; history walk advances.
