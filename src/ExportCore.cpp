#include "ExportCore.h"
#include <algorithm>
#include "rapidjson/ostreamwrapper.h"
#include "rapidjson/writer.h"

namespace foo_enhanced_playcount {
namespace exporter {

	bool plausibleUnixTime(uint64_t fileTime, int64_t nowUnix, int64_t &unixOut) {
		const uint64_t kUnixEpochFileTime = 116444736000000000ULL;
		const uint64_t kTicksPerSecond = 10000000ULL;
		if (fileTime < kUnixEpochFileTime) return false;
		const uint64_t seconds = (fileTime - kUnixEpochFileTime + kTicksPerSecond / 2) / kTicksPerSecond;
		if (seconds > (uint64_t)(std::numeric_limits<int64_t>::max)()) return false;
		const int64_t t = (int64_t)seconds;
		if (t < kEarliestPlausibleListen || t > nowUnix + kFutureToleranceSeconds) return false;
		unixOut = t;
		return true;
	}

	std::vector<int64_t> collectPlays(std::vector<int64_t> foobarPlays, std::vector<int64_t> lastfmPlays,
		bool includeFoobar, bool includeLastfm, int64_t durationSeconds, const DateRange &range)
	{
		std::vector<int64_t> plays;
		if (!includeFoobar) foobarPlays.clear();
		if (!includeLastfm) lastfmPlays.clear();
		std::sort(foobarPlays.begin(), foobarPlays.end());
		foobarPlays.erase(std::unique(foobarPlays.begin(), foobarPlays.end()), foobarPlays.end());
		std::sort(lastfmPlays.begin(), lastfmPlays.end());

		// Collapse the same scrobble stored at different offsets; keep the latest (current
		// offset, so closest to last.fm's real time after the caller removes it)
		std::vector<int64_t> scrobbles;
		for (int64_t t : lastfmPlays) {
			if (!scrobbles.empty()) {
				const int64_t gap = t - scrobbles.back();
				if (gap <= kDuplicateScrobbleGapSeconds && (durationSeconds <= 0 || gap < durationSeconds)) {
					scrobbles.back() = t;
					continue;
				}
			}
			scrobbles.push_back(t);
		}
		lastfmPlays.swap(scrobbles);

		const int64_t window = (std::max)(durationSeconds, (int64_t)0) + kMergeSlackSeconds;
		size_t s = 0;	// next unused scrobble
		for (int64_t play : foobarPlays) {
			// scrobbles whose window ends before this play can't match it or any later play
			while (s < lastfmPlays.size() && lastfmPlays[s] + window < play) {
				s++;
			}
			if (s < lastfmPlays.size() && lastfmPlays[s] - kMergeSlackSeconds <= play) {
				s++;	// duplicate of this scrobble; keep the scrobble, drop the foobar play
				continue;
			}
			plays.push_back(play);
		}
		plays.insert(plays.end(), lastfmPlays.begin(), lastfmPlays.end());

		plays.erase(std::remove_if(plays.begin(), plays.end(),
			[&range](int64_t t) { return !range.contains(t); }), plays.end());
		std::sort(plays.begin(), plays.end());
		return plays;
	}

	void sortListens(std::vector<Listen> &listens) {
		std::stable_sort(listens.begin(), listens.end(),
			[](const Listen &a, const Listen &b) { return a.listenedAt < b.listenedAt; });
	}

	void writeListenBrainz(std::ostream &out, const std::vector<TrackMeta> &tracks,
		const std::vector<Listen> &listens, bool includeMediaPlayer)
	{
		rapidjson::OStreamWrapper stream(out);
		rapidjson::Writer<rapidjson::OStreamWrapper> w(stream);
		auto str = [&w](const std::string &s) {
			w.String(s.c_str(), (rapidjson::SizeType)s.size());
		};

		for (const Listen &listen : listens) {
			const TrackMeta &t = tracks[listen.track];
			w.Reset(stream);	// each line is a separate JSON document
			w.StartObject();
			w.Key("listened_at");
			w.Int64(listen.listenedAt);
			w.Key("track_metadata");
			w.StartObject();
			w.Key("artist_name"); str(t.artist);
			w.Key("track_name"); str(t.title);
			if (!t.album.empty()) {
				w.Key("release_name"); str(t.album);
			}
			const bool hasAdditionalInfo = includeMediaPlayer || !t.tracknumber.empty() ||
				t.durationMs > 0 || !t.recordingMbid.empty() || !t.releaseMbid.empty() ||
				!t.artistMbids.empty();
			if (!hasAdditionalInfo) {
				w.EndObject();	// track_metadata
				w.EndObject();	// listen
				stream.Put('\n');
				continue;
			}
			w.Key("additional_info");
			w.StartObject();
			if (!t.tracknumber.empty()) {
				w.Key("tracknumber"); str(t.tracknumber);
			}
			if (t.durationMs > 0) {
				w.Key("duration_ms"); w.Int64(t.durationMs);
			}
			if (!t.recordingMbid.empty()) {
				w.Key("recording_mbid"); str(t.recordingMbid);
			}
			if (!t.releaseMbid.empty()) {
				w.Key("release_mbid"); str(t.releaseMbid);
			}
			if (!t.artistMbids.empty()) {
				w.Key("artist_mbids");
				w.StartArray();
				for (const std::string &id : t.artistMbids) str(id);
				w.EndArray();
			}
			if (includeMediaPlayer) {
				w.Key("media_player"); w.String("foobar2000");
			}
			w.EndObject();	// additional_info
			w.EndObject();	// track_metadata
			w.EndObject();	// listen
			stream.Put('\n');
		}
		stream.Flush();
	}

	// RFC 4180 field: line breaks become spaces; quoted if it contains a comma or quote.
	static std::string csvField(const std::string &s) {
		std::string r(s);
		std::replace_if(r.begin(), r.end(), [](char c) { return c == '\r' || c == '\n'; }, ' ');
		if (r.find_first_of(",\"") == std::string::npos) return r;
		std::string quoted = "\"";
		for (char c : r) {
			if (c == '"') quoted += '"';
			quoted += c;
		}
		quoted += '"';
		return quoted;
	}

	void writeLibreFm(std::ostream &out, const std::vector<TrackMeta> &tracks,
		const std::vector<Listen> &listens)
	{
		out << "Artist,Track,Album,Time\n";
		for (const Listen &listen : listens) {
			const TrackMeta &t = tracks[listen.track];
			out << csvField(t.artist) << ','
				<< csvField(t.title) << ','
				<< csvField(t.album) << ','
				<< listen.listenedAt << '\n';
		}
	}

} // namespace exporter
} // namespace foo_enhanced_playcount
