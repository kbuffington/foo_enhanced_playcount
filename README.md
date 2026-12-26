# foo_enhanced_playcount

Enhanced playback statistics for foobar2000

# Title formatting fields

| Fields | Contents |
|---|---|
| `%recorded_play_count%`, `%recorded_played_times%`, `%recorded_played_times_js%`, `%recorded_first_played%`, `%recorded_last_played%` | Every known listen: foobar2000 plays, imported plays (imports and ListenBrainz sync) and last.fm scrobbles, each listen counted once |
| `%imported_play_count%`, `%imported_played_times%`, `%imported_played_times_js%`, `%imported_first_played%`, `%imported_last_played%` | Imported plays only |
| `%played_times%`, `%played_times_js%`, `%played_times_raw%` | foobar2000 plays recorded by this component |
| `%lastfm_play_count%`, `%lastfm_played_times%`, `%lastfm_played_times_js%`, `%lastfm_first_played%`, `%lastfm_last_played%`, `%lastfm_added%` | last.fm scrobbles |
| `%first_played_enhanced%`, `%last_played_enhanced%` | The earliest / latest of this component's foobar2000 plays and last.fm scrobbles; falls back to foobar2000's `%first_played%` / `%last_played%` |
| `%added_enhanced%` | foobar2000's `%added%`, or the first scrobble if that's earlier |
| `%artist_last_played%` | When any track by the artist was last played |

`*_js` fields are JavaScript timestamps (milliseconds since 1970); `%played_times_raw%` is raw
Windows FILETIME values.

## Play times: start time vs. stored time

foobar2000 records a play when it counts it as played, about a minute after the track started
(at the end of a shorter track, and later if playback was paused). ListenBrainz, last.fm and
scrobblers report when the track started.

- **`%recorded_*%` and `%imported_*%` show start times.** `%recorded_*%` converts foobar2000 plays
  and last.fm scrobbles to start times before combining them, so its times match ListenBrainz.
- **The other fields show times as stored.** foobar2000 plays (`%played_times%`) are at the time
  the play was counted, about 61 seconds after the start. last.fm scrobbles (`%lastfm_*%`) are
  stored 61 seconds after last.fm's start time so that they line up with foobar2000's plays, and
  the `%*_enhanced%` fields compare the two on that shared clock. These fields are kept as they
  are for existing scripts and themes.
- The Properties dialog shows last.fm scrobbles at last.fm's actual (start) times.
- Exports write start times for both foobar2000 plays and last.fm scrobbles.

# Build notes

Visual Studio 2022 with the `Desktop development with C++` workload is required.
