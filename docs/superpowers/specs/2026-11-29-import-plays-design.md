# Import Plays ("Recorded Plays") — Design

Date: 2026-11-29

## Goal

Import listening history from files into a new per-track **recorded plays** list. This is the
first step of replacing last.fm (whose API key is going away) with ListenBrainz, with Libre.fm
possible later. Recorded plays will eventually supersede the separate foobar / last.fm play
lists; for now all three are kept side by side and only imports write to the recorded list.

## Scope

In scope:
- An "Import plays" preferences page (import type, file, replace option, Import button).
- Parsing ListenBrainz export zips, Pano Scrobbler JSONL and Libre.fm CSV (the three formats the
  exporter writes).
- Matching imported listens to library tracks and storing them in a new recorded-plays index.
- New `%recorded_*%` title formatting fields.

Out of scope (later work):
- Seeding recorded plays from existing foobar / last.fm plays.
- Appending new foobar plays to recorded plays as they happen.
- Syncing from the ListenBrainz API (export API for history, `/listens?min_ts=` for incremental),
  and a Libre.fm sync source.
- Redirecting existing fields (`%lastfm_play_count%`, `%played_times%`, ...) to recorded plays.
- A context-menu "Clear recorded plays".

## Storage: recorded-plays index

- A new metadb index with its own GUID (`guid_foo_enhanced_playcount_recorded_index`), pinned to
  the **same key** as the main index (`strPinTo`, lowercased), so every library item maps to the
  same hash as its main record. Same retention period as the other indexes.
- Record blob: `uint32 version (=1)`, `uint32 count`, then `count` × `int64` Unix seconds (listen
  start times, UTC, **no** +61s offset), sorted ascending, unique.
- Read/written as a variable-length blob (no fixed-size buffer, unlike `getRecord`), so there is
  no ~5,000-play cap.
- Older component versions don't register this index, so downgrading cannot corrupt it or the
  main records.

New `src/RecordedPlays.{h,cpp}`:
- `std::vector<int64_t> getRecordedPlays(metadb_index_hash)`
- `void setRecordedPlays(metadb_index_hash, const std::vector<int64_t>&)`
- `size_t addRecordedPlays(metadb_index_hash, const std::vector<int64_t>&)` — merges, skipping
  times already present (to the second); returns the number added.
- Registered in `addMetadbIndexes()` alongside the existing indexes.

## Parsing (pure, unit-tested)

New `src/ImportCore.{h,cpp}`, no foobar2000 dependencies, tested in `tests/ExportCoreTests.cpp`
(or a sibling test file built by `tests/run_tests.bat`):

```cpp
struct ImportedListen { int64_t time; std::string artist, title, album, recordingMbid; };
struct ParseResult { std::vector<ImportedListen> listens; size_t skipped; };
ParseResult parseListenBrainzZip(const std::string &zipBytes);
ParseResult parsePanoScrobbler(std::istream &);
ParseResult parseLibreFmCsv(std::istream &);
```

- **ListenBrainz zip**: every entry whose name ends in `.jsonl` (case-insensitive), as
  ListenBrainz's own importer does. Per line: `listened_at` (int or float seconds),
  `track_metadata.artist_name/track_name/release_name`; recording MBID from
  `track_metadata.mbid_mapping.recording_mbid`, else `additional_info.recording_mbid`. Zip
  entries read with miniz's zip reader (re-enable the archive reading APIs in
  `miniz_config.h`, keeping writing/stdio/time disabled where possible).
- **JSONL** (dropdown: "JSONL (Pano Scrobbler or ListenBrainz)"): detected per line. Pano
  Scrobbler records (`timeMs / 1000`, `track`, `artist`, `album`) or ListenBrainz listen objects
  (`listened_at` + `track_metadata`, as in older JSONL exports and ListenBrainz export months).
- **Libre.fm CSV**: header located like ListenBrainz's importer (first line containing `time`,
  `artist`, `track` columns, case-insensitive, after any number of comment lines; extra columns
  allowed); RFC 4180 quoting; `Time` in Unix seconds; `Album` optional.
- Malformed lines/rows are skipped and counted, never fatal. Times outside the plausible range
  (before 2002-01-01 or more than a day in the future) are skipped and counted, reusing
  `kEarliestPlausibleListen` / `kFutureToleranceSeconds`.
- Listens missing artist or title are skipped and counted.

## Matching

New `src/ImportMatcher.{h,cpp}` (fb2k-dependent; key normalization is pure and unit-tested):

- Built once per import on the worker thread from all library items:
  - **name key** → hashes: artist + title (+ album when `CompareAlbumFields` is on), evaluated
    with the user's Field mappings (`ArtistTfString` / `TitleTfString` / `AlbumTfString`),
    normalized like `fieldsEq` in `lastfm.cpp` (punctuation-stripped where the string has
    non-punctuation characters, case-insensitive).
  - **MBID key** → hashes: lowercased `musicbrainz_trackid` / `musicbrainz track id`.
- Each listen: if it has a recording MBID and the MBID index has it, use those hashes; otherwise
  look up the name key. All matching hashes (deduplicated) receive the listen.
- Unmatched listens are counted; the first N (e.g. 50) are logged to the console as
  `artist - title [album]`.

## UI: "Import plays" preferences page

Child of the Enhanced Playback Statistics page (like "Export plays"), new dialog
`IDD_IMPORT_PREFERENCES`, `src/ImportPreferences.cpp`:

- **Import type** dropdown: ListenBrainz (zip), Pano Scrobbler (JSONL), Libre.fm (CSV) — same
  order as `exporter::ExportFormat`. Persisted in config (appended to the end of the config
  stream like `ExportFormat`).
- **File** edit box + **Browse...** button (open dialog; filter follows import type).
- **Replace existing recorded plays** checkbox: off by default, not persisted. When on, the
  recorded list is cleared for every library item's hash before importing.
- **Import** button: enabled when the file box is non-empty. Runs a `threaded_process` (progress,
  cancellable): read file → parse → build matcher → (clear) → add per hash → refresh.
- Completion popup: listens read, matched, added, already present (skipped as duplicates),
  unmatched, invalid/skipped lines.

## Fields

Appended to `provided_fields` (names are what scripts use; indexes are internal):

| Field | Value |
|---|---|
| `%recorded_play_count%` | number of recorded plays |
| `%recorded_played_times%` | recorded play times, formatted like `%lastfm_played_times%` |
| `%recorded_played_times_js%` | as JS timestamps, like `%lastfm_played_times_js%` |
| `%recorded_first_played%` | earliest recorded play |
| `%recorded_last_played%` | latest recorded play |

After an import, `dispatch_refresh` is sent for the recorded index's changed hashes.

## Error handling

- Unreadable/invalid file (not a zip, no CSV header, I/O error) → error popup, nothing written.
- Cancel before writing starts → nothing written. Cancel during writing → stops; records already
  written stay (each record write is independent); popup not shown.
- Replace mode clears only hashes of current library items; recorded plays of tracks no longer in
  the library remain until index retention expires them.

## Testing

- Unit: each parser using output from the existing writers (`writeListenBrainzZip`,
  `writePanoScrobbler`, `writeLibreFm`) as input — round-trip; malformed lines; CSV quoting,
  comment lines, extra/reordered columns; MBID precedence; float `listened_at`; implausible times.
- Unit: merge/dedupe of recorded plays; name-key normalization.
- Manual: export → import with Replace → `%recorded_play_count%` matches exported counts; then a
  real ListenBrainz export; re-import is a no-op (0 added).

## Revision (2026-11-29): imported vs recorded plays

Imported files are of unknown provenance (our own export, ListenBrainz with last.fm imports,
third-party tools), while foobar2000's own plays are first-party. So foobar2000 plays stay
**inviolate and stored separately**, and merging happens only when fields are read:

- Storage is renamed to **imported plays** (`ImportedPlays.{h,cpp}`,
  `guid_foo_enhanced_playcount_imported_index` — same GUID value as before). It holds only
  imported listens; "Replace existing imported plays" clears only these. There is no "keep
  foobar2000 plays" option: foobar2000 plays are never touched by imports.
- `%imported_play_count%`, `%imported_played_times%`, `%imported_played_times_js%`,
  `%imported_first_played%`, `%imported_last_played%`: imported plays as stored (deduplicated only
  to the second within themselves) — for verifying imports.
- `%recorded_*%` (same five variants): the merged view, `importer::mergeRecordedPlays()` =
  `exporter::collectPlays()` with imported plays on the scrobble side: near-duplicate imported plays
  (<= 61s apart and closer than the track length) collapse to the latest; a foobar2000 play from
  60s before an imported play to track length + 60s after it is that listen (imported start time
  kept, each absorbs at most one foobar2000 play); corrupt foobar2000 times are dropped. Track
  length comes from the handle.
- last.fm scrobbles are not part of the recorded view.
