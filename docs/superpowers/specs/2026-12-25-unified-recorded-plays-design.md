# Unified Recorded Plays — Design

Date: 2026-12-25

## Goal

Make `%recorded_*%` the one field family a user needs: every known listen of a track, from all
three sources (foobar2000 plays, imported plays, last.fm scrobbles), with each listen counted
once and every time a listen **start time**.

Storage is not merged. The three sources stay stored separately and are combined when a field is
read, as `%recorded_*%` already does for foobar2000 and imported plays.

## Background

Today:

| Source | Stored where | Stored time |
|---|---|---|
| foobar2000 plays | main record (`record_t::foobarPlaytimes`) | when foobar2000 counted the play (`on_item_played`): start + ~61 s, or the end of a shorter track; later if paused |
| last.fm scrobbles | main record (`record_t::lastfmPlaytimes`) | last.fm's start time + 61 s (older versions: +0 s or +60 s, so a record can hold the same scrobble at several offsets) |
| imported plays | imported index (`ImportedPlays`) | real start time |

`%recorded_*%` = imported + foobar2000 plays, merged at read time by
`importer::mergeRecordedPlays` (which uses `exporter::collectPlays`). It leaves last.fm out, and
a foobar2000 play with no matching imported play shows at its counted time, ~61 s late.

The export already converts both stored times to start times (5.5.0b4):
`kStoredScrobbleOffsetSeconds` (61) for scrobbles, `foobarPlayStartOffset(duration)` (min(61,
duration)) for foobar2000 plays.

## Decisions

| Topic | Decision |
|---|---|
| Storage | Unchanged: three separate stores, merged at read time |
| last.fm in `%recorded_*%` | **Included** (reverses the earlier "recorded excludes last.fm" decision) |
| Times shown | Start times for all sources |
| Which time wins for a duplicated listen | imported > last.fm > foobar2000 |
| Existing fields (`%played_times%`, `%lastfm_*%`, `%*_enhanced%`, `%imported_*%`) | Unchanged, for compatibility; their stored-time quirks stay |
| Migrating scrobbles into imported plays | Not now (see Out of scope) |

### Why storage stays separate

- **Imports can be undone.** "Replace existing imported plays" and "Clear imported plays" depend
  on imported plays being separate from local plays. A bad import (wrong file, wrong field
  mappings, wrong ListenBrainz username) can be cleared and redone without touching foobar2000's
  own history.
- **Deduplication is a heuristic.** Read-time merging keeps every decision revisable: improving
  the rule corrects every track's display. Write-time merging would make each guess permanent.
- **Export needs provenance.** "foobar2000 plays only" exports (for uploading to ListenBrainz)
  must know which plays are local.
- **Cost is low.** The main record already holds both foobar2000 plays and scrobbles, so adding
  last.fm costs no extra read; the merge stays linear after sorting.

### Why last.fm is merged at read time instead of migrated

last.fm pulling still runs for users who enter their own API key, so new scrobbles keep arriving
in `lastfmPlaytimes`. Including that list at read time covers both old and new scrobbles, needs no
migration, and is trivially reversible.

## Merge rules

New pure function in `ImportCore` (no foobar2000 dependencies, unit tested), replacing the
two-source `mergeRecordedPlays`:

```cpp
// Every listen of one track from all sources, as start times (Unix seconds), each listen once.
// Inputs are stored times (Unix seconds): imported plays as stored, scrobbles with their +61 s
// offset, foobar2000 plays at their counted time. Result sorted ascending.
std::vector<int64_t> mergeRecordedPlays(const std::vector<int64_t> &importedPlays,
    const std::vector<int64_t> &storedScrobbles, const std::vector<int64_t> &storedFoobarPlays,
    int64_t durationSeconds);
```

1. **Convert to start times.** Scrobbles: `t - kStoredScrobbleOffsetSeconds`. foobar2000 plays:
   `t - foobarPlayStartOffset(durationSeconds)`. Imported plays: as stored.
2. **Combine listens from services.** Imported plays and scrobbles form one sorted "listen" list.
   Listens closer than `kDuplicateScrobbleGapSeconds` (61 s) **and** closer than the track length
   collapse to one: the same scrobble stored at legacy offsets, or a scrobble also imported from a
   ListenBrainz export of last.fm history. The kept time is the imported play's if the group has
   one, else the latest scrobble's (the current offset, as `collectPlays` does today).
3. **Absorb foobar2000 plays.** A foobar2000 play (start time) within `[listen - kMergeSlackSeconds,
   listen + duration + kMergeSlackSeconds]` is that listen and is dropped; each listen absorbs at
   most one foobar2000 play (the existing `collectPlays` rule, which still applies after the
   shift: a shifted play lands at or after the listen's start). Remaining foobar2000 plays are kept
   at their start times.
4. Sort the result.

Step 2's "imported wins" tie-break differs from `collectPlays`' "latest wins", so the function
implements steps 1–2 itself and uses `collectPlays` (or a shared helper) for step 3.

### Edge cases

- **Repeated short track:** two plays `d` seconds apart, both scrobbled: two listens, each absorbs
  one foobar2000 play.
- **Paused in the first minute:** the foobar2000 play is later than start + 61 s; still inside the
  `duration + 60 s` window unless paused for longer than the track length.
- **Unknown length (0):** foobar2000 offset 61 s; window = ±60 s; step 2 collapses on the 61 s gap
  alone.
- **Corrupt times:** dropped before merging, as today (`exporter::plausibleUnixTime`, applied to
  all three sources).

## Fields and UI

- `%recorded_play_count%`, `%recorded_played_times%`, `%recorded_played_times_js%`,
  `%recorded_first_played%`, `%recorded_last_played%`: same names and formats, new contents.
- Properties dialog "recorded" section: same change (it uses the same `recorded_plays_get`).
- `recorded_plays_get` in `fields.cpp` passes `record.lastfmPlaytimes` (already loaded by
  `getRecord`) as the new argument.
- The Import plays page text ("%recorded_*% fields combine them with foobar2000's own plays.",
  `IDD_IMPORT_PREFERENCES`) is updated to mention last.fm scrobbles too.

No new settings. A "Include last.fm scrobbles in recorded plays" option was considered and left
out: scrobbles are listening history the user already chose to pull, and duplicates are handled by
the merge.

## Compatibility

- No stored data changes, so no migration and no downgrade risk.
- Users' `%recorded_*%` values change (more plays; foobar2000-only plays ~61 s earlier). The family
  has only shipped in betas (since 5.5.0b2), so no compatibility shim.
- Export is unchanged: it still selects sources explicitly. An "export recorded plays" option
  could reuse the new merge later (out of scope).

## Out of scope

- Migrating scrobbles into imported plays (natural once last.fm pulling is removed; the read-time
  merge gives the same result in the meantime).
- Redirecting or deprecating the older fields.
- Caching merged results or removing the imported-plays mutex from reads (only if measurement
  shows a need).
- An "export recorded plays" option.

## Testing

Unit tests (`tests/ImportCoreTests.cpp`) for the new `mergeRecordedPlays`:
- each source alone (offsets removed; foobar2000 short-track offset);
- imported + scrobble of the same listen → one play at the imported time;
- legacy scrobble duplicates at +0/+60/+61 → one play;
- foobar2000 play absorbed by an imported play, by a scrobble, and kept when no listen matches
  (shown at start time);
- repeated short track (two listens, two foobar2000 plays → two plays);
- paused play still absorbed; play outside the window kept;
- unknown length;
- existing two-source expectations still hold with an empty scrobble list.

Manual: a track with foobar2000 plays, ListenBrainz-synced plays and old last.fm scrobbles shows
each listen once in `%recorded_played_times%`, with times matching ListenBrainz.
