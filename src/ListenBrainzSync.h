#pragma once
// Pure ListenBrainz sync logic with no foobar2000 dependencies, so it can be unit tested
// standalone (see tests/ListenBrainzSyncTests.cpp): parsing /1/user/{user}/listens responses and
// planning which pages to request. All times are Unix seconds.
//
// API semantics relied on: with no min_ts/max_ts, or with max_ts only, the endpoint returns the
// newest `count` listens (before max_ts, exclusive), newest first. min_ts is exclusive too. Which
// end of a min_ts range is returned when it holds more than `count` listens isn't relied on: a
// full min_ts page switches to walking down from the newest listen instead.
#include "ImportCore.h"
#include <cstdint>
#include <string>
#include <vector>

namespace foo_enhanced_playcount {
namespace listenbrainz {

	const size_t kPageSize = 1000;		// the API's maximum `count`
	const size_t kMaxSyncPages = 10;	// requests per new-listens sync

	// Persisted sync position.
	struct SyncState {
		int64_t newestSynced = 0;		// newest listen synced; 0 = never synced
		int64_t historyPosition = 0;	// history walked back to (exclusive); 0 = not started
		bool historyComplete = false;	// the walk reached the user's oldest listen

		bool operator==(const SyncState &o) const {
			return newestSynced == o.newestSynced && historyPosition == o.historyPosition &&
				historyComplete == o.historyComplete;
		}
	};

	// One page of a /listens response.
	struct ListensPage {
		bool ok = true;			// false: not a valid /listens response (see error)
		std::string error;
		size_t received = 0;	// listen objects in the page, valid or not (decides "full page")
		int64_t newest = 0;		// newest/oldest listened_at among received listens; 0 if none
		int64_t oldest = 0;
		std::vector<importer::ImportedListen> listens;	// valid listens only
		size_t skipped = 0;		// received listens that were invalid

		bool full() const { return received >= kPageSize; }
	};

	// Parses {"payload":{"count":N,"listens":[...]}}.
	ListensPage parseListensPayload(const std::string &json, int64_t nowUnix);

	// The status code of an HTTP status line ("HTTP/1.1 404 Not Found" or "404 Not Found"); 0 if none.
	int parseHttpStatus(const std::string &statusLine);

	// The message of an API error response ({"code":404,"error":"Cannot find user: x"}); empty if none.
	std::string parseErrorMessage(const std::string &json);

	// Query parameters of one /listens request; 0 = parameter omitted.
	struct Request {
		int64_t minTs = 0;
		int64_t maxTs = 0;
		size_t count = kPageSize;

		bool operator==(const Request &o) const {
			return minTs == o.minTs && maxTs == o.maxTs && count == o.count;
		}
	};

	// "count=1000[&min_ts=...][&max_ts=...]"
	std::string queryString(const Request &request);

	// Percent-encodes a URL path segment (RFC 3986 unreserved characters are kept).
	std::string encodePathSegment(const std::string &text);

	// Fetches listens newer than the synced position. First sync (newestSynced == 0): one newest
	// page, which also starts the history walk at its oldest listen (or completes it if the page
	// isn't full). Otherwise min_ts=newestSynced; if that page is full, the newest listens are
	// walked down with max_ts until reaching newestSynced, a short page, or kMaxSyncPages.
	class NewListensSync {
	public:
		explicit NewListensSync(const SyncState &state);

		bool done() const { return m_done; }
		Request nextRequest() const { return m_next; }

		// Applies the response to nextRequest(). Returns the listens to store: those newer than
		// the synced position (all of them on a first sync).
		std::vector<importer::ImportedListen> applyPage(const ListensPage &page);

		// The state to persist once done (or after a failed request: listens stored so far are
		// covered, but newestSynced only advances when the sync completed).
		SyncState state() const;

		bool hitPageCap() const { return m_hitPageCap; }
		size_t pages() const { return m_pages; }

	private:
		enum class Phase { First, MinTs, TopDown };

		const SyncState m_start;
		SyncState m_result;
		Phase m_phase;
		Request m_next;
		bool m_done = false;
		bool m_hitPageCap = false;
		size_t m_pages = 0;
		int64_t m_newestReceived = 0;
	};

	// True when a history page may be requested: synced at least once and not complete.
	bool historyPageAvailable(const SyncState &state);

	// The next history page: listens before the history position (or, when the position was
	// reset, from the newest synced listen inclusive).
	Request historyRequest(const SyncState &state);

	// Applies a history page: moves the position to its oldest listen; an empty page completes
	// the history. Returns the listens to store.
	std::vector<importer::ImportedListen> applyHistoryPage(SyncState &state, const ListensPage &page);

	// The sync state to keep after the username changed from `oldName` to `newName`
	// (compared ignoring ASCII case and surrounding spaces): reset if it's a different user.
	SyncState stateForUsername(const SyncState &state, const std::string &oldName, const std::string &newName);

	// True if both name the same user (ignoring ASCII case and surrounding spaces).
	bool sameUsername(const std::string &a, const std::string &b);

	// Username as sent to the API: surrounding spaces removed.
	std::string trimUsername(const std::string &name);

} // namespace listenbrainz
} // namespace foo_enhanced_playcount
