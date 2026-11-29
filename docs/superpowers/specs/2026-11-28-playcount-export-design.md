# Play History Export — Design

Date: 2026-11-28

## Goal

Let users export the play history stored by foo_enhanced_playcount to a file that can be
imported into ListenBrainz or Libre.fm (GNU FM).

## UI ("Export plays" preferences sub-page)

The main preferences page is a fixed size, so export lives on its own child page,
**Enhanced Playback Statistics → Export plays** (`IDD_EXPORT_PREFERENCES`,
`src/ExportPreferences.cpp`), parented via `guid_preferences_page`. It contains:

| Control | Type | Default |
|---|---|---|
| Include foobar2000 plays | checkbox | checked |
| Include last.fm scrobbles | checkbox | unchecked |
| Format | dropdown: "ListenBrainz (zip)", "Pano Scrobbler (JSONL)", "Libre.fm (CSV)" | ListenBrainz |
| From | date picker, `DTS_SHOWNONE` | blank (unchecked) |
| To | date picker, `DTS_SHOWNONE` | blank (unchecked) |
| Export… | push button | disabled if neither source is checked |

- Source checkboxes and format are persisted in `PlaycountConfig` (new fields, appended to the
  config stream with versioning so older configs still load).
- Dates are **not** persisted; they start blank every time the page opens.
- Export acts on the current on-screen control values; it does not require Apply and does not
  mark the page as changed.
- Export… opens a Save File dialog whose default extension/filter matches the selected format
  (`.zip`, `.jsonl` or `.csv`).

## Date semantics

- Blank From = no lower bound; blank To = no upper bound; both blank = everything.
- Dates are interpreted in **local time**, inclusive: From → 00:00:00, To → 23:59:59 of that day.
- If both are set and From > To, show an error and do not export.

## Data collection (new `src/Export.cpp` / `src/Export.h`)

Runs as an fb2k `threaded_process` task (progress dialog, cancellable). The UI thread snapshots
all options into an `ExportOptions` struct before starting.

1. Enumerate all media library items (`library_manager::get_all_items`).
2. For each item, compute its index hash with `clientByGUID(guid_foo_enhanced_playcount_index)`.
   Skip hashes already processed — multiple items sharing a hash share one record, and must
   only be exported once.
3. `getRecord(hash)`; skip records with no plays.
4. Evaluate metadata for the item:
   - artist / album / title using the user's **Field mappings** title-format strings
     (`ArtistTfString`, `AlbumTfString`, `TitleTfString`), compiled once per export.
   - tracknumber, length, and MusicBrainz tags if present
     (`musicbrainz_trackid`, `musicbrainz_albumid`, `musicbrainz_artistid` — may be multi-value).
5. Group records by exported artist/title/album (case-insensitive) and combine their plays.
   Several library files can map to one track (e.g. copies whose date/track tags differ, so
   their hashes differ); scrobbles are matched by those fields, so each copy holds the same
   scrobbles. Identical foobar play times within a group collapse to one. Then filter to the
   date range.
6. **Collapse duplicate scrobbles**: older component versions stored scrobble times at +0s or
   +60s (now +61s), so re-pulled records can contain the same scrobble twice up to 61s apart.
   Scrobbles of one track <= 61s apart (and closer than the track length) collapse to the latest.
7. **Merge** (only when both sources are selected): a foobar play is a duplicate of a last.fm
   scrobble of the same record if
   `scrobble_time - 60s <= foobar_time <= scrobble_time + track_length + 60s`.
   Stored scrobble times are 61s after last.fm's real start time (lastfm.cpp shifts them to
   line up with foobar's play times); the export subtracts that offset first.
   Duplicates are dropped and the scrobble is kept (its timestamp reflects track start, which
   is what both target services expect). Each scrobble can absorb at most one foobar play.
8. Collect all listens, sort ascending by timestamp, write the file.

Timestamps are stored as Windows FILETIME; convert to Unix seconds for output. Times before
2002-01-01 or more than a day in the future are corrupt (records have been seen holding 0, i.e.
`filetimestamp_invalid`, which `pfc::fileTimeWtoU` wraps to a huge value). They are skipped,
logged to the console with the track path, and counted in the completion popup.

**Known limitation:** plays pinned to hashes that no longer match any library item cannot be
exported (the hash cannot be reversed into metadata). The completion popup reports the number
of listens written and tracks processed.

## Output formats

### ListenBrainz (`.zip`)

ListenBrainz's "ListenBrainz" importer (`background/listens_importer/listenbrainz.py`, a
`ZipBaseListensImporter`) only accepts a zip and reads every `*.jsonl` entry in it. The export
mirrors ListenBrainz's own archive: one `listens/<year>/<month>.jsonl` entry per UTC month (month
not zero-padded, e.g. `listens/2009/8.jsonl`). The zip container is written by ExportCore;
entries are deflated with the vendored miniz 3.1.2 (`src/include/miniz`, MIT, configured in
`src/miniz_config.h`). Each entry's lines are:

JSON Lines: one listen object per line (shown pretty-printed below; written compact), matching ListenBrainz's export format and the `listen_type:
import` payload shape:

```json
[
  {
    "listened_at": 1700000000,
    "track_metadata": {
      "artist_name": "...",
      "track_name": "...",
      "release_name": "...",
      "additional_info": {
        "tracknumber": "3",
        "duration_ms": 245000,
        "recording_mbid": "...",
        "release_mbid": "...",
        "artist_mbids": ["..."],
        "media_player": "foobar2000"   // only if "Include media player" is checked
      }
    }
  }
]
```

- Omit `release_name` if empty, and omit any MBID / tracknumber / duration field that is absent.
- Written with the bundled RapidJSON (`PrettyWriter` not required; plain `Writer`), streamed to
  the file to avoid holding the whole document in memory.

### Libre.fm (`.csv`)

Matches Libre.fm's own data export, which ListenBrainz's "Libre.fm" importer accepts
(`listenbrainz/background/listens_importer/librefm.py` in metabrainz/listenbrainz-server; see
its `testdata/librefm*.csv`):

```
Artist,Track,Album,Time
The Horrors,New Ice Age,Primary Colours,1690347960
```

- `Time` in Unix seconds; empty Album allowed. MBIDs are not part of the format.
- RFC 4180 quoting: fields containing `,` or `"` are quoted, with `"` doubled. CR/LF inside
  fields are replaced with spaces.
- UTF-8, **no BOM**: the importer opens the file as `utf-8` and a BOM would break header
  detection.

### Pano Scrobbler (`.jsonl`)

A bare JSONL file is accepted by ListenBrainz's Pano Scrobbler importer
(`background/listens_importer/panoscrobbler.py`). One flat object per line:

```json
{"timeMs":1795897956000,"track":"...","artist":"...","album":"...","durationMs":323206,"mediaPlayerName":"foobar2000"}
```

`timeMs` and `track` are required; `album`, `durationMs`, and `mediaPlayerName` (media player
option) are omitted when absent/off. The importer has no MBID or track number fields.

## Error handling

- File open/write failure → error popup with the path; partial file removed.
- Cancel → partial file removed, no popup.
- Zero listens matched → popup saying nothing matched; no file left behind.

## Testing (manual — no test harness in project)

- Date ranges: both blank, From only, To only, both set, From > To (error).
- Sources: foobar only, last.fm only, both (verify merged duplicates are removed).
- Import the zip via ListenBrainz → Import listens → ListenBrainz, and the JSONL via
  → Pano Scrobbler.
- Validate the CSV imports via ListenBrainz Settings → Import listens → Libre.fm.
- Verify a library with duplicate-hash items exports each play once.
- Cancel mid-export leaves no file.
