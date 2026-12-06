// Standalone tests for ListenBrainzSync (no foobar2000 dependencies).
// Build & run: tests\run_tests.bat
#include "../src/ListenBrainzSync.h"
#include <cstdio>
#include <string>
#include <vector>

using namespace foo_enhanced_playcount;
using namespace foo_enhanced_playcount::listenbrainz;

static int g_failures = 0;
static int g_checks = 0;

#define CHECK(cond) do { ++g_checks; if (!(cond)) { ++g_failures; \
	std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } } while (0)

static const int64_t kNow = 1795900000;	// 2026-11-28

static std::string listenJson(int64_t t, const char *artist = "Khemmis", const char *title = "Isolation") {
	return "{\"listened_at\":" + std::to_string(t) + ",\"track_metadata\":{\"artist_name\":\"" + artist +
		"\",\"track_name\":\"" + title + "\"}}";
}

static std::string payloadJson(const std::vector<std::string> &listens) {
	std::string json = "{\"payload\":{\"count\":" + std::to_string(listens.size()) + ",\"listens\":[";
	for (size_t i = 0; i < listens.size(); i++) {
		if (i) json += ',';
		json += listens[i];
	}
	return json + "],\"user_id\":\"someone\"}}";
}

// A page of `n` valid listens from `newest` downwards, one per `step` seconds.
static ListensPage page(int64_t newest, size_t n, int64_t step = 10) {
	ListensPage p;
	p.received = n;
	for (size_t i = 0; i < n; i++) {
		importer::ImportedListen l;
		l.time = newest - (int64_t)i * step;
		l.artist = "A";
		l.title = "T";
		p.listens.push_back(l);
	}
	if (n) {
		p.newest = newest;
		p.oldest = newest - (int64_t)(n - 1) * step;
	}
	return p;
}

static Request req(int64_t minTs, int64_t maxTs) {
	Request r;
	r.minTs = minTs;
	r.maxTs = maxTs;
	return r;
}

// ---- payload parsing ----

static void test_parse_payload() {
	const std::string json = payloadJson({
		"{\"listened_at\":1795000300,\"track_metadata\":{\"artist_name\":\"Kylesa\",\"track_name\":\"Long Gone\","
			"\"release_name\":\"Spiral Shadow\",\"mbid_mapping\":{\"recording_mbid\":\"aaaa\"},"
			"\"additional_info\":{\"recording_mbid\":\"bbbb\"}}}",
		listenJson(1795000200),
		// invalid: no title, implausible time, not an object -> counted but skipped
		"{\"listened_at\":1795000100,\"track_metadata\":{\"artist_name\":\"X\"}}",
		listenJson(100),
		"42",
	});
	ListensPage p = parseListensPayload(json, kNow);
	CHECK(p.ok);
	CHECK(p.received == 5);
	CHECK(p.listens.size() == 2);
	CHECK(p.skipped == 3);
	CHECK(p.newest == 1795000300);
	CHECK(p.oldest == 100);	// listened_at counts for paging even when the listen is invalid
	CHECK(p.listens.size() == 2 && p.listens[0].artist == "Kylesa" && p.listens[0].album == "Spiral Shadow");
	CHECK(p.listens.size() == 2 && p.listens[0].recordingMbid == "aaaa");
	CHECK(p.listens.size() == 2 && p.listens[1].time == 1795000200 && p.listens[1].title == "Isolation");
	CHECK(!p.full());
}

static void test_parse_payload_empty_and_errors() {
	ListensPage p = parseListensPayload(payloadJson({}), kNow);
	CHECK(p.ok);
	CHECK(p.received == 0 && p.listens.empty() && p.newest == 0 && p.oldest == 0);

	CHECK(!parseListensPayload("not json", kNow).ok);
	CHECK(!parseListensPayload("[]", kNow).ok);
	CHECK(!parseListensPayload("{\"payload\":{}}", kNow).ok);
	CHECK(!parseListensPayload("{\"payload\":{\"listens\":{}}}", kNow).ok);
	CHECK(!parseListensPayload("{\"code\":404,\"error\":\"Cannot find user: x\"}", kNow).ok);
	CHECK(!parseListensPayload("", kNow).error.empty());
}

static void test_parse_full_page() {
	std::vector<std::string> listens;
	for (size_t i = 0; i < kPageSize; i++) listens.push_back(listenJson(1795000000 - (int64_t)i));
	ListensPage p = parseListensPayload(payloadJson(listens), kNow);
	CHECK(p.ok && p.full() && p.listens.size() == kPageSize);
	CHECK(p.newest == 1795000000 && p.oldest == 1795000000 - (int64_t)kPageSize + 1);
}

// ---- query building ----

static void test_query_string() {
	CHECK(queryString(Request()) == "count=1000");
	CHECK(queryString(req(1795000000, 0)) == "count=1000&min_ts=1795000000");
	CHECK(queryString(req(0, 1795000000)) == "count=1000&max_ts=1795000000");
	CHECK(encodePathSegment("rob_zombie-1.x~") == "rob_zombie-1.x~");
	CHECK(encodePathSegment("a b/c?\xC3\xA9") == "a%20b%2Fc%3F%C3%A9");
	CHECK(trimUsername("  someone \t") == "someone");
}

static void test_http_helpers() {
	CHECK(parseHttpStatus("HTTP/1.1 200 OK") == 200);
	CHECK(parseHttpStatus("404 Not Found") == 404);
	CHECK(parseHttpStatus("HTTP/2 429") == 429);
	CHECK(parseHttpStatus("") == 0);
	CHECK(parseHttpStatus("HTTP/1.1") == 0);
	CHECK(parseHttpStatus("OK") == 0);
	CHECK(parseHttpStatus("2000 x") == 0);
	CHECK(parseErrorMessage("{\"code\":404,\"error\":\"Cannot find user: x\"}") == "Cannot find user: x");
	CHECK(parseErrorMessage("<html>") == "");
	CHECK(parseErrorMessage("{\"code\":500}") == "");
}

// ---- first sync ----

static void test_first_sync_full_page() {
	NewListensSync sync{SyncState()};
	CHECK(!sync.done());
	CHECK(sync.nextRequest() == Request());
	auto stored = sync.applyPage(page(1795000000, kPageSize));
	CHECK(stored.size() == kPageSize);
	CHECK(sync.done());
	SyncState s = sync.state();
	CHECK(s.newestSynced == 1795000000);
	CHECK(s.historyPosition == 1795000000 - (int64_t)(kPageSize - 1) * 10);
	CHECK(!s.historyComplete);
	CHECK(historyPageAvailable(s));
}

static void test_first_sync_partial_page() {
	NewListensSync sync{SyncState()};
	auto stored = sync.applyPage(page(1795000000, 12));
	CHECK(stored.size() == 12);
	CHECK(sync.done());
	SyncState s = sync.state();
	CHECK(s.newestSynced == 1795000000);
	CHECK(s.historyPosition == 1795000000 - 110);
	CHECK(s.historyComplete);
	CHECK(!historyPageAvailable(s));
}

static void test_first_sync_empty_page() {
	NewListensSync sync{SyncState()};
	auto stored = sync.applyPage(page(0, 0));
	CHECK(stored.empty());
	CHECK(sync.done());
	SyncState s = sync.state();
	CHECK(s.newestSynced == 0);		// still a first sync next time
	CHECK(s.historyComplete);
	CHECK(!historyPageAvailable(s));
}

// ---- incremental ----

static SyncState synced(int64_t newest, int64_t history = 1700000000, bool complete = false) {
	SyncState s;
	s.newestSynced = newest;
	s.historyPosition = history;
	s.historyComplete = complete;
	return s;
}

static void test_incremental_nothing_new() {
	const SyncState start = synced(1795000000);
	NewListensSync sync(start);
	CHECK(sync.nextRequest() == req(1795000000, 0));
	auto stored = sync.applyPage(page(0, 0));
	CHECK(stored.empty());
	CHECK(sync.done());
	CHECK(sync.state() == start);
	CHECK(sync.pages() == 1);
}

static void test_incremental_some_new() {
	NewListensSync sync(synced(1795000000));
	auto stored = sync.applyPage(page(1795000500, 5, 100));
	CHECK(stored.size() == 5);
	CHECK(sync.done());
	CHECK(sync.state() == synced(1795000500));
}

static void test_incremental_ignores_synced_listens() {
	NewListensSync sync(synced(1795000000));
	// a misbehaving server returning listens at/below min_ts: they're not stored again
	auto stored = sync.applyPage(page(1795000020, 5));	// 20, 10, 0, -10, -20
	CHECK(stored.size() == 2);
	CHECK(sync.done());
	CHECK(sync.state().newestSynced == 1795000020);
}

static void test_incremental_gap_fill() {
	const int64_t n = 1795000000;
	NewListensSync sync(synced(n));
	// full min_ts page (we don't rely on which end of the range it is)
	auto stored = sync.applyPage(page(n + 30000, kPageSize));
	CHECK(stored.size() == kPageSize);
	CHECK(!sync.done());
	// then walk down from the newest listen
	CHECK(sync.nextRequest() == Request());
	stored = sync.applyPage(page(n + 25000, kPageSize));	// newest page: n+15010 .. n+25000
	CHECK(stored.size() == kPageSize);
	CHECK(!sync.done());
	CHECK(sync.nextRequest() == req(0, n + 25000 - (int64_t)(kPageSize - 1) * 10));
	stored = sync.applyPage(page(n + 15000, kPageSize));	// n+5010 .. n+15000
	CHECK(!sync.done());
	CHECK(sync.nextRequest() == req(0, n + 15000 - (int64_t)(kPageSize - 1) * 10));
	// this page reaches below newestSynced: only the newer part is stored, and the sync ends
	stored = sync.applyPage(page(n + 5000, kPageSize));	// n+5000 down to n-4990
	CHECK(stored.size() == 500);	// n+10 .. n+5000
	CHECK(sync.done());
	CHECK(!sync.hitPageCap());
	CHECK(sync.pages() == 4);
	CHECK(sync.state().newestSynced == n + 30000);	// newest received across all pages
}

static void test_incremental_gap_fill_short_page_ends() {
	const int64_t n = 1795000000;
	NewListensSync sync(synced(n));
	sync.applyPage(page(n + 30000, kPageSize));
	auto stored = sync.applyPage(page(n + 30000, 3));	// newest page not full: nothing older exists
	CHECK(stored.size() == 3);
	CHECK(sync.done());
	CHECK(sync.state().newestSynced == n + 30000);
}

static void test_incremental_page_cap() {
	const int64_t n = 1700000000;
	NewListensSync sync(synced(n));
	int64_t top = n + 1000000;
	size_t requests = 0;
	while (!sync.done() && requests < 100) {
		const Request r = sync.nextRequest();
		const int64_t newest = r.maxTs ? r.maxTs - 1 : top;
		sync.applyPage(page(newest, kPageSize, 1));
		requests++;
	}
	CHECK(requests == kMaxSyncPages);
	CHECK(sync.hitPageCap());
	CHECK(sync.state().newestSynced == top);
}

static void test_failed_sync_keeps_position() {
	const SyncState start = synced(1795000000);
	NewListensSync sync(start);
	sync.applyPage(page(1795030000, kPageSize));
	CHECK(!sync.done());
	// the next request fails: the caller persists state(), which hasn't moved
	CHECK(sync.state() == start);
}

// ---- history ----

static void test_history_page_advance() {
	SyncState s = synced(1795000000, 1790000000);
	CHECK(historyPageAvailable(s));
	CHECK(historyRequest(s) == req(0, 1790000000));
	auto stored = applyHistoryPage(s, page(1789999990, kPageSize));
	CHECK(stored.size() == kPageSize);
	CHECK(s.historyPosition == 1789999990 - (int64_t)(kPageSize - 1) * 10);
	CHECK(!s.historyComplete);
	CHECK(s.newestSynced == 1795000000);

	// a short page doesn't complete it: the next (empty) page does
	stored = applyHistoryPage(s, page(s.historyPosition - 5, 7));
	CHECK(stored.size() == 7);
	CHECK(!s.historyComplete);
	const int64_t pos = s.historyPosition;
	stored = applyHistoryPage(s, page(0, 0));
	CHECK(stored.empty());
	CHECK(s.historyComplete);
	CHECK(s.historyPosition == pos);
	CHECK(!historyPageAvailable(s));
}

static void test_history_not_started_or_reset() {
	CHECK(!historyPageAvailable(SyncState()));
	// "Reset history position": position 0, not complete -> restart from the newest synced listen
	SyncState s = synced(1795000000, 0, false);
	CHECK(historyPageAvailable(s));
	CHECK(historyRequest(s) == req(0, 1795000001));
	auto stored = applyHistoryPage(s, page(1795000000, 4));
	CHECK(stored.size() == 4);
	CHECK(s.historyPosition == 1795000000 - 30);
	CHECK(!s.historyComplete);
}

static void test_history_page_without_progress_completes() {
	SyncState s = synced(1795000000, 1790000000);
	applyHistoryPage(s, page(1790000500, 3));	// server ignored max_ts
	CHECK(s.historyComplete);
	CHECK(s.historyPosition == 1790000000);
}

// ---- username change ----

static void test_username_change() {
	const SyncState s = synced(1795000000, 1790000000, true);
	CHECK(stateForUsername(s, "Someone", "someone ") == s);
	CHECK(stateForUsername(s, "someone", "other") == SyncState());
	CHECK(stateForUsername(s, "", "someone") == SyncState());
	CHECK(sameUsername(" Someone", "someONE"));
	CHECK(!sameUsername("someone", "someone2"));
}

int main() {
	test_parse_payload();
	test_parse_payload_empty_and_errors();
	test_parse_full_page();
	test_query_string();
	test_http_helpers();
	test_first_sync_full_page();
	test_first_sync_partial_page();
	test_first_sync_empty_page();
	test_incremental_nothing_new();
	test_incremental_some_new();
	test_incremental_ignores_synced_listens();
	test_incremental_gap_fill();
	test_incremental_gap_fill_short_page_ends();
	test_incremental_page_cap();
	test_failed_sync_keeps_position();
	test_history_page_advance();
	test_history_not_started_or_reset();
	test_history_page_without_progress_completes();
	test_username_change();
	std::printf("%d checks, %d failures\n", g_checks, g_failures);
	return g_failures ? 1 : 0;
}
