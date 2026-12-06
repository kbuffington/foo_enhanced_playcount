#include "stdafx.h"
#include "Import.h"
#include "ImportCore.h"
#include "ImportedPlays.h"
#include "ListenMatcher.h"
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

	class import_task : public threaded_process_callback {
	public:
		import_task(const ImportOptions &options, metadb_handle_list items)
			: m_options(options)
			, m_items(items)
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
				case exporter::ExportFormat::PanoScrobbler: parsed = parseJsonlListens(bytes, now); break;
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
				m_matcher.build(m_items, p_abort, [&](size_t done, size_t total) { p_status.set_progress(done, total); });

				p_status.set_item("Matching listens...");
				std::unordered_map<metadb_index_hash, std::vector<int64_t>> perTrack;
				for (size_t i = 0; i < parsed.listens.size(); i++) {
					if ((i & 1023) == 0) {
						p_abort.check();
						p_status.set_progress(i, parsed.listens.size());
					}
					const ImportedListen &listen = parsed.listens[i];
					const ListenMatcher::HashList *hashes = m_matcher.match(listen);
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
					p_status.set_item("Clearing imported plays...");
					const ListenMatcher::HashList &all = m_matcher.allHashes();
					for (size_t i = 0; i < all.size(); i++) {
						if ((i & 255) == 0) {
							p_abort.check();
							p_status.set_progress(i, all.size());
						}
						const metadb_index_hash h = all[i];
						if (!getImportedPlays(h).empty()) {
							setImportedPlays(h, {});
							m_changed.insert(h);
						}
					}
				}

				p_status.set_item("Saving imported plays...");
				size_t done = 0;
				for (auto &entry : perTrack) {
					if ((done++ & 63) == 0) {
						p_abort.check();
						p_status.set_progress(done, perTrack.size());
					}
					std::vector<int64_t> &times = entry.second;
					std::sort(times.begin(), times.end());
					times.erase(std::unique(times.begin(), times.end()), times.end());
					const size_t added = addImportedPlays(entry.first, times);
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
				metadb_index_manager::get()->dispatch_refresh(guid_foo_enhanced_playcount_imported_index, hashes);
			}
			if (p_was_aborted || m_aborted) return;
			if (!m_error.is_empty()) {
				popup_message::g_complain("Could not import plays", m_error);
				return;
			}
			pfc::string8 msg;
			msg << "Read " << m_read << " listens from:\n" << m_options.path << "\n\n"
				<< "Matched " << m_matched << " listens to " << m_tracks << " library tracks.\n"
				<< "Added " << m_added << " new imported plays";
			if (m_alreadyPresent) msg << " (" << m_alreadyPresent << " were already imported)";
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

		const ImportOptions m_options;
		const metadb_handle_list m_items;
		ListenMatcher m_matcher;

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
