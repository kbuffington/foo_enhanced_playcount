#include "stdafx.h"
#include "util.h"
#include "PlaycountConfig.h"
#include <sstream>
#include "PlayedTimes.h"
#include "artistTimes.h"
#include "ImportedPlays.h"
#include "ImportCore.h"
#include "ExportCore.h"
#include <cmath>
#include <map>

using namespace foo_enhanced_playcount;

extern PlaycountConfig const& config;

namespace enhanced_playcount_fields {

	std::string getPlayTimesStr(std::vector<t_filetimestamp> playTimes, bool convertTimeStamp, bool jsTimeStamp, bool noArrayChars = false);

	enum provided_fields {
		PLAYED_TIMES,
		PLAYED_TIMES_JS,
		PLAYED_TIMES_RAW,

		LASTFM_PLAYED_TIMES,
		LASTFM_PLAYED_TIMES_JS,
		LASTFM_PLAY_COUNT,
		LASTFM_ADDED,
		LASTFM_FIRST_PLAYED,
		LASTFM_LAST_PLAYED,

		FIRST_PLAYED_ENHANCED,
		LAST_PLAYED_ENHANCED,
		ADDED_ENHANCED,

		ARTIST_LAST_PLAYED,

		// Merged: imported + foobar2000 plays, deduplicated
		RECORDED_PLAY_COUNT,
		RECORDED_PLAYED_TIMES,
		RECORDED_PLAYED_TIMES_JS,
		RECORDED_FIRST_PLAYED,
		RECORDED_LAST_PLAYED,

		// Imported plays only, as stored
		IMPORTED_PLAY_COUNT,
		IMPORTED_PLAYED_TIMES,
		IMPORTED_PLAYED_TIMES_JS,
		IMPORTED_FIRST_PLAYED,
		IMPORTED_LAST_PLAYED,

		MAX_NUM_FIELDS	// always last entry in this enum
	};

	static std::vector<t_filetimestamp> playtimes_get(metadb_index_hash hash, bool last_fm_times) {
		std::vector<t_filetimestamp> playTimes;
		record_t record = getRecord(hash);

		if (last_fm_times) {
			return record.lastfmPlaytimes;
		}
		else {
			return record.foobarPlaytimes;
		}

		return playTimes;
	}

	// The five variants shared by the %imported_*% and %recorded_*% field families.
	enum class plays_field { count, played_times, played_times_js, first_played, last_played };
	// process_field maps each family onto plays_field by offset, so their order must match it
	static_assert(RECORDED_PLAYED_TIMES - RECORDED_PLAY_COUNT == (int)plays_field::played_times &&
		RECORDED_PLAYED_TIMES_JS - RECORDED_PLAY_COUNT == (int)plays_field::played_times_js &&
		RECORDED_FIRST_PLAYED - RECORDED_PLAY_COUNT == (int)plays_field::first_played &&
		RECORDED_LAST_PLAYED - RECORDED_PLAY_COUNT == (int)plays_field::last_played, "RECORDED_* order");
	static_assert(IMPORTED_PLAYED_TIMES - IMPORTED_PLAY_COUNT == (int)plays_field::played_times &&
		IMPORTED_PLAYED_TIMES_JS - IMPORTED_PLAY_COUNT == (int)plays_field::played_times_js &&
		IMPORTED_FIRST_PLAYED - IMPORTED_PLAY_COUNT == (int)plays_field::first_played &&
		IMPORTED_LAST_PLAYED - IMPORTED_PLAY_COUNT == (int)plays_field::last_played, "IMPORTED_* order");

	// Writes one field from a sorted list of Unix play times. Returns false (field "not present")
	// when there are no plays, like the %lastfm_*% fields.
	static bool write_plays_field(plays_field kind, const std::vector<int64_t> &plays, titleformat_text_out *out) {
		if (kind == plays_field::count) {
			out->write_int(titleformat_inputtypes::meta, (t_int64)plays.size());
			return !plays.empty();
		}
		if (plays.empty()) {
			const bool list = kind == plays_field::played_times || kind == plays_field::played_times_js;
			out->write(titleformat_inputtypes::meta, list ? "[]" : "N/A");
			return false;
		}
		switch (kind) {
		case plays_field::played_times:
		case plays_field::played_times_js: {
			std::vector<t_filetimestamp> times;
			times.reserve(plays.size());
			for (int64_t t : plays) times.push_back(pfc::fileTimeUtoW((uint64_t)t));
			out->write(titleformat_inputtypes::meta, getPlayTimesStr(times, kind == plays_field::played_times,
				kind == plays_field::played_times_js).c_str());
			break;
		}
		case plays_field::first_played:
			out->write(titleformat_inputtypes::meta, foobar2000_io::format_filetimestamp(pfc::fileTimeUtoW((uint64_t)plays.front())));
			break;
		case plays_field::last_played:
			out->write(titleformat_inputtypes::meta, foobar2000_io::format_filetimestamp(pfc::fileTimeUtoW((uint64_t)plays.back())));
			break;
		default:
			break;
		}
		return true;
	}

	// Stored times as Unix seconds, dropping corrupt ones.
	static std::vector<int64_t> plausible_unix_times(const std::vector<t_filetimestamp> &times, int64_t now) {
		std::vector<int64_t> out;
		out.reserve(times.size());
		for (t_filetimestamp ft : times) {
			int64_t t;
			if (exporter::plausibleUnixTime(ft, now, t)) out.push_back(t);
		}
		return out;
	}

	// The merged "recorded plays": imported plays, last.fm scrobbles and foobar2000 plays, each
	// listen once, as start times (see importer::mergeRecordedPlays). The sources stay stored
	// separately; this is a view.
	static std::vector<int64_t> recorded_plays_get(metadb_handle *handle, metadb_index_hash hash) {
		const int64_t now = (int64_t)pfc::fileTimeWtoU(filetimestamp_from_system_timer());
		const record_t record = getRecord(hash);
		const double length = handle->get_length();
		return importer::mergeRecordedPlays(getImportedPlays(hash),
			plausible_unix_times(record.lastfmPlaytimes, now), plausible_unix_times(record.foobarPlaytimes, now),
			length > 0 ? (int64_t)std::llround(length) : 0);
	}

	static t_filetimestamp artisttime_get(metadb_index_hash hash) {

	}

	static int playcount_get(metadb_index_hash hash, bool last_fm_times) {
		record_t record = getRecord(hash);
		int count = record.numLastfmPlays;

		if (config.IncrementLastfmWithPlaycount && record.numFoobarPlays && record.numLastfmPlays) {
			t_filetimestamp lastRecordedTime;
			if (record.numLastfmPlays) {
				std::vector<t_filetimestamp>::reverse_iterator it = record.lastfmPlaytimes.rbegin();
				lastRecordedTime = *it;
			}

			std::vector<t_filetimestamp>::reverse_iterator rit = record.foobarPlaytimes.rbegin();
			if (*rit > lastRecordedTime + 300 * filetimestamp_1second_increment) { // > lastRecordedTime + 5mins
				count++;
			}
		}
		return count;
	}

	titleformat_object::ptr first_played_script;
	titleformat_object::ptr last_played_script;
	titleformat_object::ptr date_added_script;

	class metadb_display_field_provider_impl : public metadb_display_field_provider {
	public:
		t_uint32 get_field_count() {
			return MAX_NUM_FIELDS;
		}
		void get_field_name(t_uint32 index, pfc::string_base& out) {
			PFC_ASSERT(index >= 0 && index < MAX_NUM_FIELDS);
			switch (index) {
			case PLAYED_TIMES:
				out = "played_times";
				break;
			case PLAYED_TIMES_JS:
				out = "played_times_js";
				break;
			case PLAYED_TIMES_RAW:
				out = "played_times_raw";
				break;
			case LASTFM_PLAYED_TIMES:
				out = "lastfm_played_times";
				break;
			case LASTFM_PLAYED_TIMES_JS:
				out = "lastfm_played_times_js";
				break;
			case LASTFM_PLAY_COUNT:
				out = "lastfm_play_count";
				break;
			case LASTFM_ADDED:
				out = "lastfm_added";
				break;
			case LASTFM_FIRST_PLAYED:
				out = "lastfm_first_played";
				break;
			case LASTFM_LAST_PLAYED:
				out = "lastfm_last_played";
				break;
			case FIRST_PLAYED_ENHANCED:
				out = "first_played_enhanced";
				break;
			case LAST_PLAYED_ENHANCED:
				out = "last_played_enhanced";
				break;
			case ADDED_ENHANCED:
				out = "added_enhanced";
				break;
			case ARTIST_LAST_PLAYED:
				out = "artist_last_played";
				break;
			case RECORDED_PLAY_COUNT:
				out = "recorded_play_count";
				break;
			case RECORDED_PLAYED_TIMES:
				out = "recorded_played_times";
				break;
			case RECORDED_PLAYED_TIMES_JS:
				out = "recorded_played_times_js";
				break;
			case RECORDED_FIRST_PLAYED:
				out = "recorded_first_played";
				break;
			case RECORDED_LAST_PLAYED:
				out = "recorded_last_played";
				break;
			case IMPORTED_PLAY_COUNT:
				out = "imported_play_count";
				break;
			case IMPORTED_PLAYED_TIMES:
				out = "imported_played_times";
				break;
			case IMPORTED_PLAYED_TIMES_JS:
				out = "imported_played_times_js";
				break;
			case IMPORTED_FIRST_PLAYED:
				out = "imported_first_played";
				break;
			case IMPORTED_LAST_PLAYED:
				out = "imported_last_played";
				break;
			}
		}
		bool process_field(t_uint32 index, metadb_handle* handle, titleformat_text_out* out) {
			PFC_ASSERT(index >= 0 && index < MAX_NUM_FIELDS);
			metadb_index_hash hash;
			GUID meta_guid = guid_foo_enhanced_playcount_index;
			if (index == ARTIST_LAST_PLAYED) {
				meta_guid = guid_foo_enhanced_playcount_artist_index;
			}
			if (!clientByGUID(meta_guid)->hashHandle(handle, hash)) return false;
			std::vector<t_filetimestamp> playTimes, lastfmPlayTimes;
			t_filetimestamp fbTime = 0, lastfmTime = 0, firstPlayed = 0, lastPlayed = 0;
			file_info_impl info;
			unsigned int count;
			pfc::string_formatter p_out;

			switch (index) {
			case RECORDED_PLAY_COUNT:
			case RECORDED_PLAYED_TIMES:
			case RECORDED_PLAYED_TIMES_JS:
			case RECORDED_FIRST_PLAYED:
			case RECORDED_LAST_PLAYED:
				// imported plays share the main index's hash (same pin key)
				return write_plays_field((plays_field)(index - RECORDED_PLAY_COUNT), recorded_plays_get(handle, hash), out);
			case IMPORTED_PLAY_COUNT:
			case IMPORTED_PLAYED_TIMES:
			case IMPORTED_PLAYED_TIMES_JS:
			case IMPORTED_FIRST_PLAYED:
			case IMPORTED_LAST_PLAYED:
				return write_plays_field((plays_field)(index - IMPORTED_PLAY_COUNT), getImportedPlays(hash), out);
			case PLAYED_TIMES:
			case PLAYED_TIMES_JS:
			case PLAYED_TIMES_RAW:
				playTimes = playtimes_get(hash, false);
				if (!playTimes.size()) {
					out->write(titleformat_inputtypes::meta, "[]");
				}
				else {
					switch (index) {
					case PLAYED_TIMES:
						out->write(titleformat_inputtypes::meta, getPlayTimesStr(playTimes, true, false).c_str());
						break;
					case PLAYED_TIMES_JS:
						out->write(titleformat_inputtypes::meta, getPlayTimesStr(playTimes, false, true).c_str());
						break;
					case PLAYED_TIMES_RAW:
						out->write(titleformat_inputtypes::meta, getPlayTimesStr(playTimes, false, false).c_str());
						break;
					}
				}
				break;
			case LASTFM_PLAYED_TIMES:
			case LASTFM_PLAYED_TIMES_JS:
				playTimes = playtimes_get(hash, true);
				if (!playTimes.size()) {
					out->write(titleformat_inputtypes::meta, "[]");
				}
				else {
					if (index == LASTFM_PLAYED_TIMES) {
						out->write(titleformat_inputtypes::meta, getPlayTimesStr(playTimes, true, false).c_str());
					}
					else {
						out->write(titleformat_inputtypes::meta, getPlayTimesStr(playTimes, false, true).c_str());
					}
				}
				break;
			case LASTFM_PLAY_COUNT:
				count = playcount_get(hash, true);
				out->write_int(titleformat_inputtypes::meta, count);
				if (count == 0) {
					return false;
				}
				break;
			case LASTFM_ADDED:
			case LASTFM_FIRST_PLAYED:
				playTimes = playtimes_get(hash, true);
				if (!playTimes.size()) {
					out->write(titleformat_inputtypes::meta, "N/A");
					return false;
				}
				else {
					out->write(titleformat_inputtypes::meta,
						foobar2000_io::format_filetimestamp(playTimes.front()));
				}
				break;
			case LASTFM_LAST_PLAYED:
				playTimes = playtimes_get(hash, true);
				if (!playTimes.size()) {
					out->write(titleformat_inputtypes::meta, "N/A");
					return false;
				}
				else {
					out->write(titleformat_inputtypes::meta,
						foobar2000_io::format_filetimestamp(playTimes.back()));
				}
				break;
			case FIRST_PLAYED_ENHANCED:
				playTimes = playtimes_get(hash, false);
				lastfmPlayTimes = playtimes_get(hash, true);
				fbTime = lastfmTime = kNoDate;
				if (playTimes.size()) {
					fbTime = playTimes.front();
				}
				if (lastfmPlayTimes.size()) {
					lastfmTime = lastfmPlayTimes.front();
				}
				if (fbTime < lastfmTime) {
					firstPlayed = fbTime;
				}
				else {
					firstPlayed = lastfmTime;
				}
				if (firstPlayed != kNoDate) {
					out->write(titleformat_inputtypes::meta,
						foobar2000_io::format_filetimestamp(firstPlayed));
				}
				else {
					if (first_played_script.is_empty()) {
						static_api_ptr_t<titleformat_compiler>()->compile_safe_ex(first_played_script, "%first_played%");
					}
					handle->format_title(NULL, p_out, first_played_script, NULL);

					if (strcmp(p_out.toString(), "N/A")) {
						t_filetimestamp first_played = foobar2000_io::filetimestamp_from_string(p_out);
						out->write(titleformat_inputtypes::meta,
							foobar2000_io::format_filetimestamp(first_played));
					}
					else {
						out->write(titleformat_inputtypes::meta, "N/A");
						return false;
					}
				}
				break;
			case LAST_PLAYED_ENHANCED:
				playTimes = playtimes_get(hash, false);
				lastfmPlayTimes = playtimes_get(hash, true);
				if (playTimes.size()) {
					fbTime = playTimes.back();
				}
				if (lastfmPlayTimes.size()) {
					lastfmTime = lastfmPlayTimes.back();
				}
				if (fbTime > lastfmTime) {
					lastPlayed = fbTime;
				}
				else {
					lastPlayed = lastfmTime;
				}
				if (lastPlayed) {
					out->write(titleformat_inputtypes::meta,
						foobar2000_io::format_filetimestamp(lastPlayed));
				}
				else {
					if (last_played_script.is_empty()) {
						static_api_ptr_t<titleformat_compiler>()->compile_safe_ex(last_played_script, "%last_played%");
					}
					handle->format_title(NULL, p_out, last_played_script, NULL);

					if (strcmp(p_out.toString(), "N/A")) {
						t_filetimestamp last_played = foobar2000_io::filetimestamp_from_string(p_out);
						out->write(titleformat_inputtypes::meta,
							foobar2000_io::format_filetimestamp(last_played));
					}
					else {
						out->write(titleformat_inputtypes::meta, "N/A");
						return false;
					}
				}
				break;
			case ADDED_ENHANCED:
				if (date_added_script.is_empty()) {
					static_api_ptr_t<titleformat_compiler>()->compile_safe_ex(date_added_script, "%added%");
				}
				
				handle->format_title(NULL, p_out, date_added_script, NULL);

				if (strcmp(p_out.toString(), "N/A")) {
					t_filetimestamp added = foobar2000_io::filetimestamp_from_string(p_out);

					lastfmPlayTimes = playtimes_get(hash, true);
					if (lastfmPlayTimes.size() && lastfmPlayTimes.front() < added) {
						out->write(titleformat_inputtypes::meta,
							foobar2000_io::format_filetimestamp(lastfmPlayTimes.front()));
					}
					else {
						out->write(titleformat_inputtypes::meta,
							foobar2000_io::format_filetimestamp(added));
					}
				}
				else {
					// if playing a song that is not in media library %added% returns "N/A" so we should too
					out->write(titleformat_inputtypes::meta, "N/A");
					return false;
				}
				break;
			case ARTIST_LAST_PLAYED:
				artist_record_t rec = getArtistRecord(hash);
				if (rec.artistLastPlayed == kNoDate) {
					out->write(titleformat_inputtypes::meta, "N/A");
					return false;
				} else {
					out->write(titleformat_inputtypes::meta,
						foobar2000_io::format_filetimestamp(rec.artistLastPlayed));
				}
				break;
			}
			return true;
		}
	};

	static service_factory_single_t<metadb_display_field_provider_impl> g_metadb_display_field_provider_impl;

	std::string t_uint64_to_string(t_uint64 value, bool jsTimestamp) {
		std::ostringstream os;
		if (jsTimestamp) {
			t_uint64 jsValue = util::timestampWindowsToJS(value);	// convert to unix timestamp, then add milliseconds for JS
			os << jsValue;
		}
		else {
			os << value;
		}
		return os.str();
	}

	static std::string getPlayTimesStr(std::vector<t_filetimestamp> playTimes, bool convertTimeStamp, bool jsTimeStamp, bool noArrayChars) {
		std::string str;
		size_t index = 0;

		if (!noArrayChars) {
			str += "[";
		}
		for (std::vector<t_filetimestamp>::iterator it = playTimes.begin(); it != playTimes.end(); ++it, ++index) {
			if (*it != 0) {
				if (convertTimeStamp) {
					if (!noArrayChars) {
						str += "\"";
					}
					str.append(foobar2000_io::format_filetimestamp(*it));
					if (!noArrayChars) {
						str += "\"";
					}
				}
				else {
					str += t_uint64_to_string(*it, jsTimeStamp);
				}
				if (index + 1 < playTimes.size()) {
					str.append(", ");
				}
			}
		}
		if (!noArrayChars) {
			str += "]";
		}
		return str;
	}

	// "1 time", "7 times" for the Properties dialog's counts
	static pfc::string8 timesText(uint64_t count) {
		pfc::string8 out;
		out << count << (count == 1 ? " time" : " times");
		return out;
	}

	static const char strPropertiesGroup[] = "Enhanced Playback Statistics (Last.fm scrobble data)";

	// This class provides our information for the properties dialog
	class track_property_provider_impl : public track_property_provider_v2 {
	public:
		void workThisIndex(GUID const& whichID, double priorityBase, metadb_handle_list_cref p_tracks, track_property_callback& p_out) {
			auto client = clientByGUID(whichID);
			pfc::avltree_t<metadb_index_hash> hashes;
			std::map<metadb_index_hash, metadb_handle_ptr> handleOf;	// one track per record, for its length
			const size_t trackCount = p_tracks.get_count();
			for (size_t trackWalk = 0; trackWalk < trackCount; ++trackWalk) {
				metadb_index_hash hash;
				if (client->hashHandle(p_tracks[trackWalk], hash)) {
					hashes += hash;
					handleOf.emplace(hash, p_tracks[trackWalk]);
				}
			}

			// Merged recorded plays (all sources, deduplicated), like %recorded_*%: count and
			// first/last across the selection; the list only when exactly one record has any.
			uint64_t recorded_playcount = 0;
			int64_t first_recorded = 0, last_recorded = 0;
			pfc::string8 recorded_times;
			{
				size_t recordsWithPlays = 0;
				std::vector<int64_t> onlyPlays;
				for (const auto &entry : handleOf) {
					std::vector<int64_t> plays = recorded_plays_get(entry.second.get_ptr(), entry.first);
					if (plays.empty()) continue;
					recorded_playcount += plays.size();
					if (recordsWithPlays == 0 || plays.front() < first_recorded) first_recorded = plays.front();
					if (recordsWithPlays == 0 || plays.back() > last_recorded) last_recorded = plays.back();
					recordsWithPlays++;
					onlyPlays.swap(plays);
				}
				if (recordsWithPlays == 1) {
					std::vector<t_filetimestamp> times;
					times.reserve(onlyPlays.size());
					for (int64_t t : onlyPlays) times.push_back(pfc::fileTimeUtoW((uint64_t)t));
					recorded_times = getPlayTimesStr(times, true, false, true).c_str();
				}
			}

			uint64_t lastfm_playcount = 0;
			pfc::string8 first_scrobble_str = "", last_scrobble_str, scrobble_times;
			{
				size_t count = 0;
				bool bFirst = true;
				bool bVarComments = false;
				record_t first_record;
				t_filetimestamp first_scrobble = 0, last_scrobble = kNoDate;
				for (auto i = hashes.first(); i.is_valid(); ++i) {
					record_t rec = getRecord(*i);
					if (rec.numLastfmPlays) {
						lastfm_playcount += rec.numLastfmPlays;

						count++;

						if (bFirst) {
							first_record = rec;
							first_scrobble = rec.lastfmPlaytimes.front();
							last_scrobble = rec.lastfmPlaytimes.back();
						}
						else {
							if (rec.lastfmPlaytimes.front() < first_scrobble) {
								first_scrobble = rec.lastfmPlaytimes.front();
							}
							if (rec.lastfmPlaytimes.back() > last_scrobble) {
								last_scrobble = rec.lastfmPlaytimes.back();
							}
						}

						bFirst = false;
					}
				}


				// Stored scrobbles are last.fm's start time + 61s (to line up with foobar2000's play
				// times, see lastfm.cpp); the Properties dialog shows last.fm's actual times instead.
				const t_filetimestamp storedOffset = 61 * filetimestamp_1second_increment;
				if (count == 1) {
					if (first_record.numLastfmPlays > 0) {
						std::vector<t_filetimestamp> actual(first_record.lastfmPlaytimes);
						for (auto &t : actual) t -= storedOffset;
						scrobble_times = getPlayTimesStr(actual, true, false, true).c_str();
#define MAX_PROPERTY_LENGTH 500
						if (scrobble_times.get_length() > MAX_PROPERTY_LENGTH) {
							scrobble_times.truncate(MAX_PROPERTY_LENGTH);
							scrobble_times += "...";
						}
					}
					else {
						scrobble_times = "N/A";
					}
				}
				if (first_scrobble != 0) {
					first_scrobble_str = foobar2000_io::format_filetimestamp(first_scrobble - storedOffset);
					last_scrobble_str = foobar2000_io::format_filetimestamp(last_scrobble - storedOffset);
				}
			}

			// Recorded lines first: count always, first/last only when there are plays
			p_out.set_property(strPropertiesGroup, priorityBase - 4, PFC_string_formatter() << "Recorded playcount", timesText(recorded_playcount));
			if (recorded_playcount > 0) {
				p_out.set_property(strPropertiesGroup, priorityBase - 3, PFC_string_formatter() << "First recorded",
					foobar2000_io::format_filetimestamp(pfc::fileTimeUtoW((uint64_t)first_recorded)));
				p_out.set_property(strPropertiesGroup, priorityBase - 2, PFC_string_formatter() << "Last recorded",
					foobar2000_io::format_filetimestamp(pfc::fileTimeUtoW((uint64_t)last_recorded)));
			}
			if (recorded_times.length() > 0) {
				if (recorded_times.get_length() > MAX_PROPERTY_LENGTH) {
					recorded_times.truncate(MAX_PROPERTY_LENGTH);
					recorded_times += "...";
				}
				p_out.set_property(strPropertiesGroup, priorityBase - 1, PFC_string_formatter() << "Recorded plays", recorded_times);
			}

			// Scrobble count when there are scrobbles, or when a last.fm API key is set (then 0 is
			// informative: scrobbles could be pulled). The other last.fm lines only with scrobbles.
			if (lastfm_playcount > 0 || config.LastfmApiKey.get_length() > 0) {
				p_out.set_property(strPropertiesGroup, priorityBase + 0, PFC_string_formatter() << "Scrobbled", timesText(lastfm_playcount));
			}
			if (lastfm_playcount > 0) {
				p_out.set_property(strPropertiesGroup, priorityBase + 1, PFC_string_formatter() << "First scrobble", first_scrobble_str);
				p_out.set_property(strPropertiesGroup, priorityBase + 2, PFC_string_formatter() << "Last scrobble", last_scrobble_str);
				if (scrobble_times.length() > 0) {
					p_out.set_property(strPropertiesGroup, priorityBase + 3, PFC_string_formatter() << "Last.fm scrobbles", scrobble_times);
				}
			}
		}
		void enumerate_properties(metadb_handle_list_cref p_tracks, track_property_callback& p_out) {
			workThisIndex(guid_foo_enhanced_playcount_index, 0, p_tracks, p_out);
		}
		void enumerate_properties_v2(metadb_handle_list_cref p_tracks, track_property_callback_v2& p_out) {
			if (p_out.is_group_wanted(strPropertiesGroup)) {
				enumerate_properties(p_tracks, p_out);
			}
		}

		bool is_our_tech_info(const char* p_name) {
			// If we do stuff with tech infos read from the file itself (see file_info::info_* methods), signal whether this field belongs to us
			// We don't do any of this, hence false
			return false;
		}

	};


	static service_factory_single_t<track_property_provider_impl> g_track_property_provider_impl;
}