#pragma once
// ListenBrainz sync: pulls the user's listens into imported plays. New listens at startup and
// every 25 tracks started; one history page (walking back) every 50 tracks started. At most one
// sync runs at a time, on the simple_thread_pool. All functions are main thread only.

namespace foo_enhanced_playcount {
namespace listenbrainz {

	// After the media library is initialized: syncs new listens.
	void onLibraryInitialized();

	// For every track started: advances the 25-track (session) and 50-track (persisted) counters
	// and starts the syncs they trigger.
	void onTrackStarted();

	// Call when the username setting changed: resets the sync position if it's a different user
	// and allows syncing again after a "user not found" error.
	void onUsernameChanged(const char *oldName, const char *newName);

	// After the settings were applied: syncs new listens if sync is now available.
	void onSettingsApplied();

	// True while a sync is queued or running.
	bool isSyncing();

	// Clears the history position so the walk restarts from the newest synced listen.
	void resetHistoryPosition();

	// Status lines for the preferences page.
	pfc::string8 newestSyncedText();
	pfc::string8 historyText();
	pfc::string8 lastErrorText();	// empty if the last sync succeeded

	// Aborts a running sync (component shutdown).
	void shutdown();

} // namespace listenbrainz
} // namespace foo_enhanced_playcount
