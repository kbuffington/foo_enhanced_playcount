#include "stdafx.h"
#include "Export.h"
#include "globals.h"
#include "PlaycountConfig.h"
#include "PlayedTimes.h"
#include <cmath>
#include <cctype>
#include <fstream>
#include <unordered_map>
#include <unordered_set>

namespace foo_enhanced_playcount {

	using namespace exporter;

	int64_t LocalDateToUnix(const SYSTEMTIME &date, bool endOfDay) {
		SYSTEMTIME local = {};
		local.wYear = date.wYear;
		local.wMonth = date.wMonth;
		local.wDay = date.wDay;
		if (endOfDay) {
			local.wHour = 23;
			local.wMinute = 59;
			local.wSecond = 59;
		}
		SYSTEMTIME utc;
		FILETIME ft;
		if (!TzSpecificLocalTimeToSystemTime(nullptr, &local, &utc) || !SystemTimeToFileTime(&utc, &ft)) {
			throw pfc::exception("Invalid date");
		}
		ULARGE_INTEGER li;
		li.LowPart = ft.dwLowDateTime;
		li.HighPart = ft.dwHighDateTime;
		return (int64_t)pfc::fileTimeWtoU(li.QuadPart);
	}

namespace {

	std::string metaFirst(const file_info &info, std::initializer_list<const char *> names) {
		for (const char *name : names) {
			const char *value = info.meta_get(name, 0);
			if (value && *value) return value;
		}
		return std::string();
	}

	std::vector<std::string> metaAll(const file_info &info, std::initializer_list<const char *> names) {
		std::vector<std::string> values;
		for (const char *name : names) {
			t_size idx = info.meta_find(name);
			if (idx == pfc_infinite) continue;
			for (t_size i = 0; i < info.meta_enum_value_count(idx); i++) {
				const char *value = info.meta_enum_value(idx, i);
				if (value && *value) values.push_back(value);
			}
			if (!values.empty()) break;
		}
		return values;
	}

	// Scrobble times are stored 61s after last.fm's real start time so they line up with
	// foobar's play times (see lastfm.cpp). Export the real start time instead.
	constexpr int64_t kStoredScrobbleOffsetSeconds = 61;

	// Converts stored times to Unix seconds, dropping corrupt ones (counted in `skipped`).
	std::vector<int64_t> toUnix(const std::vector<t_filetimestamp> &times, int64_t nowUnix,
		size_t &skipped, int64_t offsetSeconds = 0)
	{
		std::vector<int64_t> out;
		out.reserve(times.size());
		for (t_filetimestamp ft : times) {
			int64_t t;
			if (plausibleUnixTime(ft, nowUnix, t)) {
				out.push_back(t - offsetSeconds);
			} else {
				skipped++;
			}
		}
		return out;
	}

	// All plays for one exported track. Several library files (and so several records) can
	// map to the same artist/title/album, e.g. copies of an album whose date or track number
	// tags differ. Scrobbles are matched by those fields, so each copy holds the same
	// scrobbles and they must be combined before collapsing duplicates.
	struct TrackGroup {
		TrackMeta meta;
		std::vector<int64_t> foobarPlays;
		std::vector<int64_t> lastfmPlays;
		int64_t durationSeconds = 0;
	};

	std::string groupKey(const TrackMeta &meta) {
		std::string key = meta.artist + '\x1f' + meta.title + '\x1f' + meta.album;
		for (char &c : key) {
			c = (char)std::tolower((unsigned char)c);	// ASCII only; leaves UTF-8 bytes alone
		}
		return key;
	}

	class export_task : public threaded_process_callback {
	public:
		export_task(const ExportOptions &options, metadb_handle_list items)
			: m_options(options)
			, m_items(items)
			, m_artistTf(Config.ArtistTfString)
			, m_albumTf(Config.AlbumTfString)
			, m_titleTf(Config.TitleTfString)
		{
		}

		void run(threaded_process_status &p_status, abort_callback &p_abort) override {
			try {
				titleformat_object::ptr artistScript, albumScript, titleScript;
				auto compiler = titleformat_compiler::get();
				compiler->compile_safe_ex(artistScript, m_artistTf);
				compiler->compile_safe_ex(albumScript, m_albumTf);
				compiler->compile_safe_ex(titleScript, m_titleTf);

				std::vector<TrackGroup> groups;
				std::unordered_map<std::string, size_t> groupIndex;
				std::unordered_set<metadb_index_hash> seen;
				auto client = clientByGUID(guid_foo_enhanced_playcount_index);
				const int64_t now = (int64_t)pfc::fileTimeWtoU(filetimestamp_from_system_timer());
				m_now = now;
				const t_size count = m_items.get_count();

				for (t_size i = 0; i < count; i++) {
					p_abort.check();
					p_status.set_progress(i, count);
					const metadb_handle_ptr &item = m_items[i];

					metadb_index_hash hash;
					if (!client->hashHandle(item, hash) || !seen.insert(hash).second) continue;

					record_t record = getRecord(hash);
					if (record.foobarPlaytimes.empty() && record.lastfmPlaytimes.empty()) continue;

					metadb_info_container::ptr infoRef;
					if (!item->get_info_ref(infoRef)) continue;
					const file_info &info = infoRef->info();
					const double length = info.get_length();

					TrackMeta meta;
					pfc::string8 text;
					item->format_title(nullptr, text, artistScript, nullptr);
					meta.artist = text.c_str();
					item->format_title(nullptr, text, titleScript, nullptr);
					meta.title = text.c_str();
					item->format_title(nullptr, text, albumScript, nullptr);
					meta.album = text.c_str();
					meta.tracknumber = metaFirst(info, {"tracknumber"});
					meta.durationMs = length > 0 ? std::llround(length * 1000) : 0;
					meta.recordingMbid = metaFirst(info, {"musicbrainz_trackid", "musicbrainz track id"});
					meta.releaseMbid = metaFirst(info, {"musicbrainz_albumid", "musicbrainz album id"});
					meta.artistMbids = metaAll(info, {"musicbrainz_artistid", "musicbrainz artist id"});

					size_t skipped = 0;
					std::vector<int64_t> foobar, lastfm;
					if (m_options.includeFoobar) {
						// stored at the time foobar2000 counted the play; export the start time
						foobar = toUnix(record.foobarPlaytimes, now, skipped,
							foobarPlayStartOffset((int64_t)std::llround(length)));
					}
					if (m_options.includeLastfm) {
						lastfm = toUnix(record.lastfmPlaytimes, now, skipped, kStoredScrobbleOffsetSeconds);
					}
					if (skipped) {
						m_skippedCount += skipped;
						FB2K_console_formatter() << COMPONENT_NAME ": Export skipped " << skipped
							<< " invalid play time(s) for \"" << meta.artist.c_str() << " - "
							<< meta.title.c_str() << "\" (" << item->get_path() << ")";
					}

					auto found = groupIndex.emplace(groupKey(meta), groups.size());
					if (found.second) {
						groups.emplace_back();
						groups.back().meta = std::move(meta);
					}
					TrackGroup &group = groups[found.first->second];
					group.foobarPlays.insert(group.foobarPlays.end(), foobar.begin(), foobar.end());
					group.lastfmPlays.insert(group.lastfmPlays.end(), lastfm.begin(), lastfm.end());
					group.durationSeconds = (std::max)(group.durationSeconds, (int64_t)std::llround(length));
				}

				std::vector<TrackMeta> tracks;
				std::vector<Listen> listens;
				for (TrackGroup &group : groups) {
					p_abort.check();
					std::vector<int64_t> plays = collectPlays(std::move(group.foobarPlays),
						std::move(group.lastfmPlays), m_options.includeFoobar, m_options.includeLastfm,
						group.durationSeconds, m_options.range);
					if (plays.empty()) continue;
					const size_t trackIndex = tracks.size();
					tracks.push_back(std::move(group.meta));
					for (int64_t t : plays) {
						listens.push_back({t, trackIndex});
					}
				}

				m_trackCount = tracks.size();
				m_listenCount = listens.size();
				if (listens.empty()) return;

				sortListens(listens);
				p_status.set_item("Writing file...");
				writeFile(tracks, listens);
			}
			catch (exception_aborted const &) {
				// on_done() reports nothing on abort
			}
			catch (std::exception const &e) {
				m_error = e.what();
			}
		}

		void on_done(HWND p_wnd, bool p_was_aborted) override {
			if (p_was_aborted) return;
			if (!m_error.is_empty()) {
				popup_message::g_complain("Could not export plays", m_error);
			} else if (m_listenCount == 0) {
				popup_message::g_show("No plays matched the selected sources and date range. No file was written.",
					COMPONENT_NAME ": Export plays");
			} else {
				pfc::string8 msg;
				msg << "Exported " << m_listenCount << " listens from " << m_trackCount << " tracks to:\n" << m_options.path;
				if (m_skippedCount) {
					msg << "\n\nSkipped " << m_skippedCount << " invalid play time(s); see the console for the affected tracks.";
				}
				popup_message::g_show(msg, COMPONENT_NAME ": Export plays");
			}
		}

	private:
		void writeFile(const std::vector<TrackMeta> &tracks, const std::vector<Listen> &listens) {
			pfc::stringcvt::string_wide_from_utf8 widePath(m_options.path);
			{
				std::ofstream out(widePath.get_ptr(), std::ios::binary | std::ios::trunc);
				if (!out) {
					pfc::string8 msg;
					msg << "Unable to open file for writing:\n" << m_options.path;
					throw pfc::exception(msg);
				}
				try {
					switch (m_options.format) {
					case ExportFormat::ListenBrainzZip:
						writeListenBrainzZip(out, tracks, listens, m_options.includeMediaPlayer, m_now);
						break;
					case ExportFormat::PanoScrobbler:
						writePanoScrobbler(out, tracks, listens, m_options.includeMediaPlayer);
						break;
					case ExportFormat::LibreFm:
						writeLibreFm(out, tracks, listens);
						break;
					case ExportFormat::ListenBrainzJsonl:
						writeListenBrainz(out, tracks, listens, m_options.includeMediaPlayer);
						break;
					}
				}
				catch (...) {
					out.close();
					DeleteFileW(widePath.get_ptr());
					throw;
				}
				out.flush();
				if (out) return;
			}
			DeleteFileW(widePath.get_ptr());
			pfc::string8 msg;
			msg << "Error while writing file:\n" << m_options.path;
			throw pfc::exception(msg);
		}

		const ExportOptions m_options;
		const metadb_handle_list m_items;
		const pfc::string8 m_artistTf, m_albumTf, m_titleTf;
		pfc::string8 m_error;
		size_t m_trackCount = 0;
		size_t m_listenCount = 0;
		size_t m_skippedCount = 0;
		int64_t m_now = 0;
	};

} // namespace

	void RunExport(const ExportOptions &options, HWND parent) {
		try {
			metadb_handle_list items = options.items;
			if (items.get_count() == 0) library_manager::get()->get_all_items(items);

			service_ptr_t<threaded_process_callback> cb = new service_impl_t<export_task>(options, items);
			threaded_process::get()->run_modeless(cb,
				threaded_process::flag_show_progress | threaded_process::flag_show_abort | threaded_process::flag_show_item,
				parent,
				COMPONENT_NAME ": Exporting plays");
		}
		catch (std::exception const &e) {
			popup_message::g_complain("Could not export plays", e);
		}
	}

} // namespace foo_enhanced_playcount
