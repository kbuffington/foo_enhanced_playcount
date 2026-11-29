# Import Plays Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Import ListenBrainz zip / Pano Scrobbler JSONL / Libre.fm CSV files into a new per-track
"recorded plays" index, exposed via `%recorded_*%` fields, from a new "Import plays" prefs page.

**Architecture:** Pure parsing + key normalization in `ImportCore` (unit-tested standalone, like
`ExportCore`). `RecordedPlays` stores a sorted int64 list per hash in a new metadb index.
`Import.cpp` runs the import on a `threaded_process`: parse → build library match index → write.
`ImportPreferences.cpp` is the UI page.

**Tech Stack:** C++20, foobar2000 SDK 2026-10-01, RapidJSON, miniz (zip reader enabled),
standalone `cl` tests (`tests/run_tests.bat`).

Spec: `docs/superpowers/specs/2026-11-29-import-plays-design.md`

---

## File map

| File | Responsibility |
|---|---|
| `src/miniz_config.h` | Swap `MINIZ_NO_ARCHIVE_APIS` → `MINIZ_NO_ARCHIVE_WRITING_APIS` (reader on). |
| `src/ImportCore.h/.cpp` (new) | `ImportedListen`, `ParseResult`, `parseListenBrainzZip`, `parsePanoScrobbler`, `parseLibreFmCsv`, `normalizeMatchText`, `mergeTimes`. No fb2k. |
| `tests/ImportCoreTests.cpp` (new) | Round-trip tests using `ExportCore` writers + malformed/edge cases. |
| `tests/run_tests.bat` | Build and run both test executables. |
| `src/globals.h` | `guid_foo_enhanced_playcount_recorded_index`. |
| `src/PlayedTimes.cpp` | Register recorded index (own client instance, same pin pattern). |
| `src/RecordedPlays.h/.cpp` (new) | get/set/add recorded plays (blob: version, count, int64[]). |
| `src/Import.h/.cpp` (new) | `ImportOptions`, `RunImport()`: threaded_process, matcher, writes, popup, refresh. |
| `src/fields.cpp` | `%recorded_play_count/_played_times/_played_times_js/_first_played/_last_played%`. |
| `src/PlaycountConfig.h/.cpp` | `ImportFormat` (uint32) appended after `ExportFormat` with the same try/catch read. |
| `src/resource.h`, `src/foo_enhanced_playcount.rc` | `IDD_IMPORT_PREFERENCES` + controls. |
| `src/ImportPreferences.cpp` (new) | Page: type combo, file edit + Browse, Replace checkbox, Import button. |
| `src/foo_enhanced_playcount.vcxproj(.filters)` | New files. |

## Tasks

### Task 1: ImportCore parsers + normalization (TDD)
- [ ] Enable miniz zip reader in `miniz_config.h`; confirm existing tests still pass.
- [ ] Write `tests/ImportCoreTests.cpp`: LB zip round trip (writer → parser; MBID from
      `additional_info`), `mbid_mapping` precedence over `additional_info`, float `listened_at`,
      non-`.jsonl` entries ignored, malformed line counted; Pano round trip, `timeMs` rounding,
      missing `timeMs`/`track` skipped; Libre CSV round trip incl. quotes/commas, comment lines
      before header, reordered/extra columns (`userid`), case-insensitive header, no header →
      error; implausible times skipped; `normalizeMatchText` (case, punctuation, whitespace,
      all-punctuation strings kept); `mergeTimes` (sorted, unique, returns added count).
- [ ] Add to `run_tests.bat`; run → fails (no ImportCore).
- [ ] Implement `src/ImportCore.h/.cpp`; run → pass. Commit.

### Task 2: Recorded-plays storage + fields
- [ ] GUID in `globals.h`; register index in `addMetadbIndexes()` (+ cleanup on failure).
- [ ] `RecordedPlays.h/.cpp` get/set/add using `mergeTimes`.
- [ ] Fields in `fields.cpp` (append enum + names + `process_field` cases).
- [ ] Add files to project; build x64; commit.

### Task 3: Import runner
- [ ] `Import.h/.cpp`: read file bytes (wide path), dispatch parser by format, build name/MBID
      index from library on worker thread, optional clear, `addRecordedPlays` per hash, counts,
      console log of first 50 unmatched, popup, `dispatch_refresh` on recorded index (main thread).
- [ ] Build x64; commit.

### Task 4: UI page + config
- [ ] `ImportFormat` config field; resource IDs + dialog; `ImportPreferences.cpp`.
- [ ] Build x64 + x86, Debug + Release; tests; commit.

### Task 5: Manual verification
- [ ] Export (zip/JSONL/CSV) → Import with Replace → `%recorded_play_count%` sums match export.
- [ ] Re-import same file → 0 added.
- [ ] Real ListenBrainz export import.
