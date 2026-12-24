#include "stdafx.h"
#include "ListenBrainz.h"
#include "ListenBrainzClient.h"
#include "ListenBrainzSync.h"
#include "ListenMatcher.h"
#include "ImportedPlays.h"
#include "globals.h"
#include "PlaycountConfig.h"
#include "thread_pool.h"
#include <memory>
#include <optional>
#include <unordered_map>
#include <unordered_set>

namespace foo_enhanced_playcount {
namespace listenbrainz {

namespace {

	const unsigned kNewListensInterval = 25;	// tracks started per new-listens sync (per session)
#ifdef _DEBUG
	const unsigned kHistoryInterval = 5;		// debug builds: walk the history faster for testing
#else
	const unsigned kHistoryInterval = 50;		// tracks started per history page (persisted)
#endif
	const size_t kMaxUnmatchedLogged = 10;

	// Main-thread state.
	bool g_running = false;					// a sync task is queued or running
	unsigned g_tracksSinceNewListens = 0;
	unsigned g_generation = 0;				// bumped when the sync position is reset under a task
	std::string g_userNotFound;				// username that got a 404; not synced until it changes
	pfc::string8 g_lastError;

	// Abort for the running sync, set at shutdown. Created per sync, never at static init:
	// abort_callback_impl's constructor looks up a foobar2000 service, which isn't available while
	// the DLL is loading (a global one makes the component fail to load).
	std::shared_ptr<abort_callback_impl> g_abort;
	bool g_quitting = false;

	SyncState configState() {
		SyncState s;
		s.newestSynced = Config.LbNewestSynced;
		s.historyPosition = Config.LbHistoryPosition;
		s.historyComplete = Config.LbHistoryComplete;
		return s;
	}

	void setConfigState(const SyncState &s) {
		Config.LbNewestSynced = s.newestSynced;
		Config.LbHistoryPosition = s.historyPosition;
		Config.LbHistoryComplete = s.historyComplete;
	}

	std::string username() {
		return trimUsername(Config.ListenBrainzUsername.c_str());
	}

	bool canSync() {
		return Config.ListenBrainzAvailable() && (g_userNotFound.empty() || !sameUsername(username(), g_userNotFound));
	}

	pfc::string8 formatTime(int64_t unixTime) {
		return foobar2000_io::format_filetimestamp(pfc::fileTimeUtoW((uint64_t)unixTime)).c_str();
	}

	// One sync: runs on a worker thread, then finishes on the main thread.
	class SyncJob {
	public:
		SyncJob(bool newListens, bool historyPage)
			: m_newListens(newListens)
			, m_historyPage(historyPage)
			, m_username(username())
			, m_start(configState())
			, m_generation(g_generation)
			, m_abortPtr(std::make_shared<abort_callback_impl>())
			, m_abort(*m_abortPtr)
		{
			m_matcher.emplace();	// reads Config, so on the main thread
		}

		// Worker thread. False if aborted (shutting down): don't finish().
		bool run() {
			m_state = m_start;
			try {
				if (m_newListens) syncNewListens();
				if (m_historyPage && m_status == FetchStatus::Ok && historyPageAvailable(m_state)) syncHistoryPage();
				if (!m_toStore.empty()) store();
			}
			catch (exception_aborted const &) {
				return false;
			}
			catch (std::exception const &e) {
				m_status = FetchStatus::Failed;
				m_error = e.what();
				m_state = m_start;	// fetched listens may not be stored: fetch them again next time
			}
			m_matcher.reset();
			return true;
		}

		std::shared_ptr<abort_callback_impl> abortPtr() const { return m_abortPtr; }

		// Main thread.
		void finish() {
			g_running = false;
			if (!m_changed.empty()) {
				pfc::list_t<metadb_index_hash> hashes;
				for (metadb_index_hash h : m_changed) hashes += h;
				metadb_index_manager::get()->dispatch_refresh(guid_foo_enhanced_playcount_imported_index, hashes);
			}
			if (m_fetched) {
				pfc::string_formatter msg;
				msg << COMPONENT_NAME ": ListenBrainz sync: fetched " << m_fetched << " listens; " << m_matched
					<< " matched library tracks, adding " << m_added << " new imported plays";
				if (m_unmatched) msg << "; " << m_unmatched << " unmatched";
				if (m_skipped) msg << "; " << m_skipped << " invalid";
				console::print(msg);
			}
			// Keep the position unless the user changed the username or reset it meanwhile.
			if (m_generation == g_generation && !(m_state == m_start)) setConfigState(m_state);

			switch (m_status) {
			case FetchStatus::Ok:
				g_lastError = "";
				break;
			case FetchStatus::UserNotFound:
				if (m_generation == g_generation) g_userNotFound = m_username;
				g_lastError = PFC_string_formatter() << "User \"" << m_username.c_str() << "\" not found";
				break;
			case FetchStatus::RateLimited: {
				const int64_t until = rateLimitedUntil();
				g_lastError = "Rate limited by ListenBrainz";
				if (until) g_lastError << " until " << formatTime(until);
				break;
			}
			case FetchStatus::Failed:
				g_lastError = m_error.c_str();
				break;
			}
		}

	private:
		void syncNewListens() {
			NewListensSync sync(m_state);
			while (!sync.done()) {
				FetchResult r = fetchListens(m_username, sync.nextRequest(), m_abort);
				if (r.status != FetchStatus::Ok) {
					m_status = r.status;
					m_error = r.error;
					break;
				}
				m_fetched += r.page.received;
				m_skipped += r.page.skipped;
				auto listens = sync.applyPage(r.page);
				m_toStore.insert(m_toStore.end(), listens.begin(), listens.end());
			}
			m_state = sync.state();
			if (sync.hitPageCap()) {
				FB2K_console_formatter() << COMPONENT_NAME ": ListenBrainz sync: stopped after " << sync.pages()
					<< " pages; older new listens are left to the history walk";
			}
		}

		void syncHistoryPage() {
			FetchResult r = fetchListens(m_username, historyRequest(m_state), m_abort);
			if (r.status != FetchStatus::Ok) {
				m_status = r.status;
				m_error = r.error;
				return;
			}
			m_fetched += r.page.received;
			m_skipped += r.page.skipped;
			auto listens = applyHistoryPage(m_state, r.page);
			m_toStore.insert(m_toStore.end(), listens.begin(), listens.end());
		}

		void store() {
			auto items = std::make_shared<metadb_handle_list>();
			fb2k::inMainThreadSynchronous([items] { library_manager::get()->get_all_items(*items); }, m_abort);
			m_abort.check();
			m_matcher->build(*items, m_abort);

			std::unordered_map<metadb_index_hash, std::vector<int64_t>> perTrack;
			for (const auto &listen : m_toStore) {
				const ListenMatcher::HashList *hashes = m_matcher->match(listen);
				if (!hashes || hashes->empty()) {
					if (++m_unmatched <= kMaxUnmatchedLogged) {
						FB2K_console_formatter() << COMPONENT_NAME ": ListenBrainz sync: no library match for \""
							<< listen.artist.c_str() << " - " << listen.title.c_str() << "\""
							<< (listen.album.empty() ? "" : " [") << listen.album.c_str()
							<< (listen.album.empty() ? "" : "]");
					}
					continue;
				}
				m_matched++;
				for (metadb_index_hash h : *hashes) perTrack[h].push_back(listen.time);
			}
			for (auto &entry : perTrack) {
				m_abort.check();
				std::vector<int64_t> &times = entry.second;
				std::sort(times.begin(), times.end());
				times.erase(std::unique(times.begin(), times.end()), times.end());
				const size_t added = addImportedPlays(entry.first, times);
				m_added += added;
				if (added) m_changed.push_back(entry.first);
			}
		}

		const bool m_newListens, m_historyPage;
		const std::string m_username;
		const SyncState m_start;
		const unsigned m_generation;
		const std::shared_ptr<abort_callback_impl> m_abortPtr;
		abort_callback &m_abort;
		std::optional<ListenMatcher> m_matcher;

		SyncState m_state;
		FetchStatus m_status = FetchStatus::Ok;
		std::string m_error;
		std::vector<importer::ImportedListen> m_toStore;
		std::vector<metadb_index_hash> m_changed;
		size_t m_fetched = 0, m_skipped = 0, m_matched = 0, m_unmatched = 0, m_added = 0;
	};

	class sync_task : public simple_thread_task {
	public:
		explicit sync_task(std::shared_ptr<SyncJob> job) : m_job(std::move(job)) {}

		void run() override {
			if (!m_job->run()) return;
			auto job = m_job;
			fb2k::inMainThread([job] { job->finish(); });
		}

	private:
		std::shared_ptr<SyncJob> m_job;
	};

	// Starts a sync unless one is running (then the trigger is skipped).
	void startSync(bool newListens, bool historyPage) {
		if (g_running || !canSync() || (!newListens && !historyPageAvailable(configState()))) return;
		if (g_quitting) return;
		auto job = std::make_shared<SyncJob>(newListens, historyPage);
		g_abort = job->abortPtr();
		auto *task = new sync_task(job);
		g_running = true;
		if (!simple_thread_pool::instance().enqueue(task)) {
			delete task;
			g_running = false;
		}
	}

} // namespace

	void onLibraryInitialized() {
		startSync(true, false);
	}

	void onTrackStarted() {
		if (!Config.ListenBrainzAvailable()) return;
		const bool newListens = ++g_tracksSinceNewListens >= kNewListensInterval;
		if (newListens) g_tracksSinceNewListens = 0;
		const bool historyPage = ++Config.LbTracksSinceHistoryPage >= kHistoryInterval;
		if (historyPage) Config.LbTracksSinceHistoryPage = 0;
		if (newListens || historyPage) startSync(newListens, historyPage);
	}

	void onUsernameChanged(const char *oldName, const char *newName) {
		const SyncState state = configState();
		const SyncState next = stateForUsername(state, oldName, newName);
		if (!(next == state)) {
			setConfigState(next);
			Config.LbTracksSinceHistoryPage = 0;
			g_generation++;
		}
		g_userNotFound.clear();
		g_lastError = "";
	}

	void onSettingsApplied() {
		startSync(true, false);
	}

	bool isSyncing() {
		return g_running;
	}

	void resetHistoryPosition() {
		SyncState s = configState();
		s.historyPosition = 0;
		s.historyComplete = false;
		setConfigState(s);
		g_generation++;
	}

	pfc::string8 newestSyncedText() {
		const int64_t t = Config.LbNewestSynced;
		pfc::string8 text = "Newest listen synced: ";
		text << (t ? formatTime(t) : pfc::string8("never"));
		return text;
	}

	pfc::string8 historyText() {
		if (Config.LbHistoryComplete) return "History: complete";
		if (!Config.LbNewestSynced) return "History: not started";
		const int64_t t = Config.LbHistoryPosition;
		pfc::string8 text = "History synced back to: ";
		text << (t ? formatTime(t) : pfc::string8("newest listen (restarting)"));
		return text;
	}

	pfc::string8 lastErrorText() {
		return g_lastError;
	}

	void shutdown() {
		g_quitting = true;
		if (g_abort) g_abort->abort();
		g_abort.reset();
	}

} // namespace listenbrainz
} // namespace foo_enhanced_playcount
