#include "ExportCore.h"
#include "miniz_config.h"
#include <algorithm>
#include <map>
#include <sstream>
#include <stdexcept>
#include <utility>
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

	int64_t foobarPlayStartOffset(int64_t durationSeconds) {
		if (durationSeconds <= 0) return kFoobarPlayCountedAfterSeconds;
		return (std::min)(durationSeconds, kFoobarPlayCountedAfterSeconds);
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

	void writePanoScrobbler(std::ostream &out, const std::vector<TrackMeta> &tracks,
		const std::vector<Listen> &listens, bool includeMediaPlayer)
	{
		rapidjson::OStreamWrapper stream(out);
		rapidjson::Writer<rapidjson::OStreamWrapper> w(stream);
		auto str = [&w](const std::string &s) {
			w.String(s.c_str(), (rapidjson::SizeType)s.size());
		};
		for (const Listen &listen : listens) {
			const TrackMeta &t = tracks[listen.track];
			w.Reset(stream);
			w.StartObject();
			w.Key("timeMs"); w.Int64(listen.listenedAt * 1000);
			w.Key("track"); str(t.title);
			w.Key("artist"); str(t.artist);
			if (!t.album.empty()) {
				w.Key("album"); str(t.album);
			}
			if (t.durationMs > 0) {
				w.Key("durationMs"); w.Int64(t.durationMs);
			}
			if (includeMediaPlayer) {
				w.Key("mediaPlayerName"); w.String("foobar2000");
			}
			w.EndObject();
			stream.Put('\n');
		}
		stream.Flush();
	}

	// Days since 1970-01-01 to a civil date (Howard Hinnant's algorithm).
	static void civilFromUnix(int64_t unixTime, int &year, int &month, int &day) {
		int64_t days = unixTime / 86400;
		if (unixTime % 86400 < 0) days--;
		days += 719468;
		const int64_t era = (days >= 0 ? days : days - 146096) / 146097;
		const unsigned doe = (unsigned)(days - era * 146097);
		const unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
		const unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
		const unsigned mp = (5 * doy + 2) / 153;
		day = (int)(doy - (153 * mp + 2) / 5 + 1);
		month = (int)(mp < 10 ? mp + 3 : mp - 9);
		year = (int)((int64_t)yoe + era * 400 + (month <= 2 ? 1 : 0));
	}

	void utcYearMonth(int64_t unixTime, int &year, int &month) {
		int day;
		civilFromUnix(unixTime, year, month, day);
	}

	uint32_t crc32(const void *data, size_t size) {
		static const auto table = [] {
			std::vector<uint32_t> t(256);
			for (uint32_t i = 0; i < 256; i++) {
				uint32_t c = i;
				for (int k = 0; k < 8; k++) c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
				t[i] = c;
			}
			return t;
		}();
		uint32_t crc = 0xFFFFFFFFu;
		const unsigned char *p = static_cast<const unsigned char *>(data);
		for (size_t i = 0; i < size; i++) crc = table[(crc ^ p[i]) & 0xFF] ^ (crc >> 8);
		return crc ^ 0xFFFFFFFFu;
	}

	static void put16(std::string &s, uint32_t v) {
		s += (char)(v & 0xFF);
		s += (char)((v >> 8) & 0xFF);
	}

	static void put32(std::string &s, uint32_t v) {
		put16(s, v & 0xFFFF);
		put16(s, v >> 16);
	}

	// Raw deflate (no zlib header), as stored in zip entries.
	static std::string deflateRaw(const std::string &data) {
		const int flags = (int)tdefl_create_comp_flags_from_zip_params(MZ_DEFAULT_LEVEL, -MZ_DEFAULT_WINDOW_BITS, MZ_DEFAULT_STRATEGY);
		size_t outLen = 0;
		void *out = tdefl_compress_mem_to_heap(data.data(), data.size(), &outLen, flags);
		if (!out) throw std::runtime_error("Unable to compress export data");
		std::string compressed((const char *)out, outLen);
		mz_free(out);
		return compressed;
	}

	void writeListenBrainzZip(std::ostream &out, const std::vector<TrackMeta> &tracks,
		const std::vector<Listen> &listens, bool includeMediaPlayer, int64_t nowUnix)
	{
		std::map<std::pair<int, int>, std::vector<Listen>> months;
		for (const Listen &listen : listens) {
			int year, month;
			utcYearMonth(listen.listenedAt, year, month);
			months[{year, month}].push_back(listen);
		}
		if (months.size() > 0xFFFF) throw std::runtime_error("Too many months for a zip archive");

		int y, mo, d;
		civilFromUnix(nowUnix, y, mo, d);
		const int64_t secs = ((nowUnix % 86400) + 86400) % 86400;
		const uint32_t dosTime = (uint32_t)((secs / 3600) << 11 | ((secs / 60) % 60) << 5 | (secs % 60) / 2);
		const uint32_t dosDate = (uint32_t)(((y < 1980 ? 0 : y - 1980) << 9) | (mo << 5) | d);

		std::string central;
		uint64_t offset = 0;
		for (const auto &entry : months) {
			std::ostringstream lines;
			writeListenBrainz(lines, tracks, entry.second, includeMediaPlayer);
			const std::string data = lines.str();
			const std::string name = "listens/" + std::to_string(entry.first.first) + "/" +
				std::to_string(entry.first.second) + ".jsonl";
			if (data.size() > 0xFFFFFFFFu || offset > 0xFFFFFFFFu) {
				throw std::runtime_error("Export is too large for a zip archive");
			}
			const uint32_t crc = crc32(data.data(), data.size());
			const std::string compressed = deflateRaw(data);
			if (compressed.size() > 0xFFFFFFFFu) throw std::runtime_error("Export is too large for a zip archive");

			std::string header;
			put32(header, 0x04034b50u);		// local file header
			put16(header, 20);				// version needed: 2.0 (deflate)
			put16(header, 0);				// flags
			put16(header, 8);				// method: deflate
			put16(header, dosTime);
			put16(header, dosDate);
			put32(header, crc);
			put32(header, (uint32_t)compressed.size());
			put32(header, (uint32_t)data.size());
			put16(header, (uint32_t)name.size());
			put16(header, 0);				// extra length
			header += name;
			out.write(header.data(), header.size());
			out.write(compressed.data(), compressed.size());

			put32(central, 0x02014b50u);	// central directory header
			put16(central, 20);				// version made by
			put16(central, 20);				// version needed
			put16(central, 0);				// flags
			put16(central, 8);				// method: deflate
			put16(central, dosTime);
			put16(central, dosDate);
			put32(central, crc);
			put32(central, (uint32_t)compressed.size());
			put32(central, (uint32_t)data.size());
			put16(central, (uint32_t)name.size());
			put16(central, 0);				// extra length
			put16(central, 0);				// comment length
			put16(central, 0);				// disk number
			put16(central, 0);				// internal attributes
			put32(central, 0);				// external attributes
			put32(central, (uint32_t)offset);
			central += name;

			offset += header.size() + compressed.size();
		}
		if (offset + central.size() > 0xFFFFFFFFu) throw std::runtime_error("Export is too large for a zip archive");

		std::string end;
		put32(end, 0x06054b50u);			// end of central directory
		put16(end, 0);
		put16(end, 0);
		put16(end, (uint32_t)months.size());
		put16(end, (uint32_t)months.size());
		put32(end, (uint32_t)central.size());
		put32(end, (uint32_t)offset);
		put16(end, 0);						// comment length
		out.write(central.data(), central.size());
		out.write(end.data(), end.size());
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
