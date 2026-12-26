#pragma once
// Pure export logic with no foobar2000 dependencies, so it can be unit tested standalone
// (see tests/ExportCoreTests.cpp). All timestamps are Unix seconds.
#include <cstdint>
#include <limits>
#include <ostream>
#include <string>
#include <vector>

namespace foo_enhanced_playcount {
namespace exporter {

	// Values are persisted in the config and match the format dropdown's order.
	enum class ExportFormat : uint32_t {
		ListenBrainzZip = 0,	// ListenBrainz export archive (listens/YYYY/M.jsonl)
		PanoScrobbler = 1,		// Pano Scrobbler JSONL, accepted by ListenBrainz's Pano Scrobbler importer
		LibreFm = 2,			// Libre.fm CSV export layout
		// Not user-selectable (beyond kExportFormatCount): plain JSONL of ListenBrainz listen
		// objects, used by the debug-only "Export last.fm scrobbles" context menu command.
		ListenBrainzJsonl = 3,
	};
	// Number of user-selectable formats (dropdown entries / valid persisted values).
	constexpr uint32_t kExportFormatCount = 3;

	// Slack, in seconds, on both sides of the track's play window when deciding if a foobar
	// play and a last.fm scrobble are the same listen.
	constexpr int64_t kMergeSlackSeconds = 60;

	// Scrobble times are stored 61s after last.fm's real start time so they line up with
	// foobar2000's play times (see lastfm.cpp). Exports and %recorded_*% subtract it.
	constexpr int64_t kStoredScrobbleOffsetSeconds = 61;

	// foobar2000 plays are recorded when foobar2000 counts the play (on_item_played), about a
	// minute after the track started (observed: 61s after the start time scrobblers report), or
	// at the end of a shorter track. Exports subtract this to report the start time.
	constexpr int64_t kFoobarPlayCountedAfterSeconds = 61;

	// Seconds to subtract from a stored foobar2000 play time to get the listen's start time:
	// kFoobarPlayCountedAfterSeconds, or the track length if shorter (unknown length: <= 0).
	int64_t foobarPlayStartOffset(int64_t durationSeconds);

	// Older component versions stored scrobble times with a +0s or +60s offset (now +61s), so a
	// re-pulled record can hold the same scrobble up to 61s apart. Scrobbles of one track this
	// close together (and closer than the track's length) are collapsed to the latest one.
	constexpr int64_t kDuplicateScrobbleGapSeconds = 61;

	// Earliest time accepted as a real listen: 2002-01-01, before foobar2000 or Audioscrobbler
	// existed. Anything earlier in a record is corrupt (e.g. a stored filetimestamp_invalid).
	constexpr int64_t kEarliestPlausibleListen = 1009843200;
	// How far past "now" a listen may be, to allow for clock skew.
	constexpr int64_t kFutureToleranceSeconds = 86400;

	// Converts a Windows FILETIME to Unix seconds (rounded like pfc::fileTimeWtoU, but without
	// unsigned wraparound). Returns false if the time isn't plausible as a listen.
	bool plausibleUnixTime(uint64_t fileTime, int64_t nowUnix, int64_t &unixOut);

	// Inclusive range. Defaults to unbounded on both ends.
	struct DateRange {
		int64_t from = (std::numeric_limits<int64_t>::min)();
		int64_t to = (std::numeric_limits<int64_t>::max)();
		bool contains(int64_t t) const { return t >= from && t <= to; }
	};

	struct TrackMeta {
		std::string artist;
		std::string title;
		std::string album;
		std::string tracknumber;
		std::string recordingMbid;
		std::string releaseMbid;
		std::vector<std::string> artistMbids;
		int64_t durationMs = 0;
	};

	struct Listen {
		int64_t listenedAt;
		size_t track;	// index into the TrackMeta vector
	};

	// Combines the selected play sources for one track and filters them to the range.
	// Identical foobar play times and duplicate scrobbles (see kDuplicateScrobbleGapSeconds)
	// are collapsed first, so plays from several records of the same track can be passed in.
	// When both sources are included, a foobar play that falls within
	// [scrobble - kMergeSlackSeconds, scrobble + durationSeconds + kMergeSlackSeconds] is a duplicate of
	// that scrobble and dropped; each scrobble absorbs at most one foobar play. Merging happens
	// before range filtering. Result is sorted ascending.
	std::vector<int64_t> collectPlays(std::vector<int64_t> foobarPlays, std::vector<int64_t> lastfmPlays,
		bool includeFoobar, bool includeLastfm, int64_t durationSeconds, const DateRange &range);

	void sortListens(std::vector<Listen> &listens);

	// JSON Lines: one ListenBrainz listen object per line. additional_info is omitted when empty.
	void writeListenBrainz(std::ostream &out, const std::vector<TrackMeta> &tracks,
		const std::vector<Listen> &listens, bool includeMediaPlayer);

	// Zip archive laid out like ListenBrainz's own export: one listens/<year>/<month>.jsonl
	// entry per UTC month (month not zero-padded), each written by writeListenBrainz and
	// deflated with miniz. nowUnix sets the entries' modification time.
	void writeListenBrainzZip(std::ostream &out, const std::vector<TrackMeta> &tracks,
		const std::vector<Listen> &listens, bool includeMediaPlayer, int64_t nowUnix);

	// Pano Scrobbler JSONL, one flat object per line: timeMs, track, artist, and album,
	// durationMs, mediaPlayerName when present. Read by ListenBrainz's Pano Scrobbler importer.
	void writePanoScrobbler(std::ostream &out, const std::vector<TrackMeta> &tracks,
		const std::vector<Listen> &listens, bool includeMediaPlayer);

	// UTC calendar year and month (1-12) of a Unix time.
	void utcYearMonth(int64_t unixTime, int &year, int &month);

	// Standard CRC-32 (as used by zip).
	uint32_t crc32(const void *data, size_t size);

	// CSV in the layout of Libre.fm's own data export, which ListenBrainz can import:
	// header "Artist,Track,Album,Time", Time in Unix seconds. Write it as UTF-8 without a BOM
	// (ListenBrainz's importer would not find the header otherwise).
	void writeLibreFm(std::ostream &out, const std::vector<TrackMeta> &tracks,
		const std::vector<Listen> &listens);

} // namespace exporter
} // namespace foo_enhanced_playcount
