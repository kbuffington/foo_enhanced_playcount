#include "stdafx.h"
#include "Import.h"
#include "ImportCore.h"
#include "RecordedPlays.h"
#include "globals.h"
#include "PlaycountConfig.h"
#include "PlayedTimes.h"
#include <fstream>
#include <iterator>
#include <unordered_map>
#include <unordered_set>

namespace foo_enhanced_playcount {

	using namespace importer;

namespace {

	const size_t kMaxUnmatchedLogged = 50;

	// Lowercases (Unicode) and normalizes one name component for matching.
	std::string matchText(const char *text) {
		return normalizeMatchText(pfc::stringToLower(text).c_str());
	}

	std::string nameKey(const std::string &artist, const std::string &title) {
		return artist + '\x1f' + title;
	}

	std::string nameAlbumKey(const std::string &artist, const std::string &title, const std::string &album) {
		return artist + '\x1f' + title + '\x1f' + album;
	}

	using HashList = std::vector<metadb_index_hash>;

	void addUnique(HashList &list, metadb_index_hash hash) {
		if (std::find(list.begin(), list.end(), hash) == list.end()) list.push_back(hash);
	}

	// Lookups from listen identity to the record hashes of matching library tracks.
	struct LibraryIndex {
		std::unordered_map<std::string, HashList> byName;		// artist + title
		std::unordered_map<std::string, HashList> byNameAlbum;	// artist + title + album
		std::unordered_map<std::string, HashList> byMbid;		// recording MBID (lowercase)
		std::vector<metadb_index_hash> allHashes;				// every library track, unique
	};

	class import_task : public threaded_process_callback {
	public:
		import_task(const ImportOptions &options, metadb_handle_list items)
			: m_options(options)
			, m_items(items)
			, m_artistTf(Config.ArtistTfString)
			, m_albumTf(Config.AlbumTfString)
			, m_titleTf(Config.TitleTfString)
			, m_compareAlbum(Config.CompareAlbumFields)
		{
		}

		void run(threaded_process_status &p_status, abort_callback &p_abort) override {
			try {
				p_status.set_item("Reading file...");
				const std::string bytes = readFile();
				p_abort.check();

				p_status.set_item("Parsing listens...");
				const int64_t now = (int64_t)pfc::fileTimeWtoU(filetimestamp_from_system_timer());
				ParseResult parsed;
				switch (m_options.format) {
				case exporter::ExportFormat::ListenBrainzZip: parsed = parseListenBrainzZip(bytes, now); break;
				case exporter::ExportFormat::PanoScrobbler: parsed = parsePanoScrobbler(bytes, now); break;
				case exporter::ExportFormat::LibreFm: parsed = parseLibreFmCsv(bytes, now); break;
				}
				if (!parsed.ok) {
					m_error = parsed.error.c_str();
					return;
				}
				m_read = parsed.listens.size();
				m_skippedLines = parsed.skipped;
				p_abort.check();

				p_status.set_item("Indexing media library...");
				LibraryIndex index = buildIndex(p_status, p_abort);

				p_status.set_item("Matching listens...");
				std::unordered_map<metadb_index_hash, std::vector<int64_t>> perTrack;
				for (size_t i = 0; i < parsed.listens.size(); i++) {
					if ((i & 1023) == 0) {
						p_abort.check();
						p_status.set_progress(i, parsed.listens.size());
					}
					const ImportedListen &listen = parsed.listens[i];
					const HashList *hashes = match(index, listen);
					if (!hashes || hashes->empty()) {
						m_unmatched++;
						if (m_unmatched <= kMaxUnmatchedLogged) {
							FB2K_console_formatter() << COMPONENT_NAME ": Import: no library match for \""
								<< listen.artist.c_str() << " - " << listen.title.c_str() << "\""
								<< (listen.album.empty() ? "" : " [") << listen.album.c_str()
								<< (listen.album.empty() ? "" : "]");
						}
						continue;
					}
					m_matched++;
					for (metadb_index_hash h : *hashes) perTrack[h].push_back(listen.time);
				}
				if (m_unmatched > kMaxUnmatchedLogged) {
					FB2K_console_formatter() << COMPONENT_NAME ": Import: ... and " << (m_unmatched - kMaxUnmatchedLogged)
						<< " more unmatched listens";
				}
				p_abort.check();

				// Writing starts here; records written before a cancel stay written (and are refreshed).
				if (m_options.replace) {
					p_status.set_item("Clearing recorded plays...");
					for (size_t i = 0; i < index.allHashes.size(); i++) {
						if ((i & 255) == 0) {
							p_abort.check();
							p_status.set_progress(i, index.allHashes.size());
						}
						const metadb_index_hash h = index.allHashes[i];
						if (!getRecordedPlays(h).empty()) {
							setRecordedPlays(h, {});
							m_changed.insert(h);
						}
					}
				}

				p_status.set_item("Saving recorded plays...");
				size_t done = 0;
				for (auto &entry : perTrack) {
					if ((done++ & 63) == 0) {
						p_abort.check();
						p_status.set_progress(done, perTrack.size());
					}
					std::vector<int64_t> &times = entry.second;
					std::sort(times.begin(), times.end());
					times.erase(std::unique(times.begin(), times.end()), times.end());
					const size_t added = addRecordedPlays(entry.first, times);
					m_added += added;
					m_alreadyPresent += times.size() - added;
					if (added) m_changed.insert(entry.first);
				}
				m_tracks = perTrack.size();
			}
			catch (exception_aborted const &) {
				m_aborted = true;
			}
			catch (std::exception const &e) {
				m_error = e.what();
			}
		}

		void on_done(HWND p_wnd, bool p_was_aborted) override {
			if (!m_changed.empty()) {
				pfc::list_t<metadb_index_hash> hashes;
				for (metadb_index_hash h : m_changed) hashes += h;
				metadb_index_manager::get()->dispatch_refresh(guid_foo_enhanced_playcount_recorded_index, hashes);
			}
			if (p_was_aborted || m_aborted) return;
			if (!m_error.is_empty()) {
				popup_message::g_complain("Could not import plays", m_error);
				return;
			}
			pfc::string8 msg;
			msg << "Read " << m_read << " listens from:\n" << m_options.path << "\n\n"
				<< "Matched " << m_matched << " listens to " << m_tracks << " library tracks.\n"
				<< "Added " << m_added << " new recorded plays";
			if (m_alreadyPresent) msg << " (" << m_alreadyPresent << " were already recorded)";
			msg << ".";
			if (m_unmatched) {
				msg << "\n\n" << m_unmatched << " listens didn't match any library track; see the console for examples.";
			}
			if (m_skippedLines) {
				msg << "\n\nSkipped " << m_skippedLines << " invalid entries (malformed, missing artist/title, or implausible time).";
			}
			popup_message::g_show(msg, COMPONENT_NAME ": Import plays");
		}

	private:
		std::string readFile() {
			pfc::stringcvt::string_wide_from_utf8 widePath(m_options.path);
			std::ifstream in(widePath.get_ptr(), std::ios::binary);
			if (!in) {
				pfc::string8 msg;
				msg << "Unable to open file:\n" << m_options.path;
				throw pfc::exception(msg);
			}
			std::string bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
			if (in.bad()) {
				pfc::string8 msg;
				msg << "Error while reading file:\n" << m_options.path;
				throw pfc::exception(msg);
			}
			return bytes;
		}

		LibraryIndex buildIndex(threaded_process_status &p_status, abort_callback &p_abort) {
			titleformat_object::ptr artistScript, albumScript, titleScript;
			auto compiler = titleformat_compiler::get();
			compiler->compile_safe_ex(artistScript, m_artistTf);
			compiler->compile_safe_ex(albumScript, m_albumTf);
			compiler->compile_safe_ex(titleScript, m_titleTf);

			LibraryIndex index;
			std::unordered_set<metadb_index_hash> seen;
			auto client = clientByGUID(guid_foo_enhanced_playcount_index);
			const t_size count = m_items.get_count();
			pfc::string8 text;
			for (t_size i = 0; i < count; i++) {
				if ((i & 255) == 0) {
					p_abort.check();
					p_status.set_progress(i, count);
				}
				const metadb_handle_ptr &item = m_items[i];
				metadb_index_hash hash;
				if (!client->hashHandle(item, hash)) continue;
				if (seen.insert(hash).second) index.allHashes.push_back(hash);

				item->format_title(nullptr, text, artistScript, nullptr);
				const std::string artist = matchText(text);
				item->format_title(nullptr, text, titleScript, nullptr);
				const std::string title = matchText(text);
				if (!artist.empty() && !title.empty()) {
					addUnique(index.byName[nameKey(artist, title)], hash);
					if (m_compareAlbum) {
						item->format_title(nullptr, text, albumScript, nullptr);
						addUnique(index.byNameAlbum[nameAlbumKey(artist, title, matchText(text))], hash);
					}
				}

				metadb_info_container::ptr infoRef;
				if (item->get_info_ref(infoRef)) {
					const file_info &info = infoRef->info();
					for (const char *tag : {"musicbrainz_trackid", "musicbrainz track id"}) {
						const char *mbid = info.meta_get(tag, 0);
						if (mbid && *mbid) {
							addUnique(index.byMbid[pfc::stringToLower(mbid).c_str()], hash);
							break;
						}
					}
				}
			}
			return index;
		}

		// MBID first; then names, including the album when "Compare Album field" is on and the
		// listen has one (like last.fm scrobble matching).
		const HashList *match(const LibraryIndex &index, const ImportedListen &listen) const {
			if (!listen.recordingMbid.empty()) {
				auto it = index.byMbid.find(pfc::stringToLower(listen.recordingMbid.c_str()).c_str());
				if (it != index.byMbid.end()) return &it->second;
			}
			const std::string artist = matchText(listen.artist.c_str());
			const std::string title = matchText(listen.title.c_str());
			if (m_compareAlbum && !listen.album.empty()) {
				auto it = index.byNameAlbum.find(nameAlbumKey(artist, title, matchText(listen.album.c_str())));
				return it == index.byNameAlbum.end() ? nullptr : &it->second;
			}
			auto it = index.byName.find(nameKey(artist, title));
			return it == index.byName.end() ? nullptr : &it->second;
		}

		const ImportOptions m_options;
		const metadb_handle_list m_items;
		const pfc::string8 m_artistTf, m_albumTf, m_titleTf;
		const bool m_compareAlbum;

		pfc::string8 m_error;
		bool m_aborted = false;
		size_t m_read = 0, m_skippedLines = 0, m_matched = 0, m_unmatched = 0;
		size_t m_tracks = 0, m_added = 0, m_alreadyPresent = 0;
		std::unordered_set<metadb_index_hash> m_changed;	// written records, refreshed in on_done
	};

} // namespace

	void RunImport(const ImportOptions &options, HWND parent) {
		try {
			metadb_handle_list items;
			library_manager::get()->get_all_items(items);

			service_ptr_t<threaded_process_callback> cb = new service_impl_t<import_task>(options, items);
			threaded_process::get()->run_modeless(cb,
				threaded_process::flag_show_progress | threaded_process::flag_show_abort | threaded_process::flag_show_item,
				parent,
				COMPONENT_NAME ": Importing plays");
		}
		catch (std::exception const &e) {
			popup_message::g_complain("Could not import plays", e);
		}
	}

} // namespace foo_enhanced_playcount
