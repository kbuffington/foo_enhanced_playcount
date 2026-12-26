// Standalone tests for ImportCore (no foobar2000 dependencies).
// Build & run: tests\run_tests.bat
#include "../src/ImportCore.h"
#include "../src/ExportCore.h"
#include <algorithm>
#include <cstdio>
#include <sstream>
#include <string>
#include <vector>

using namespace foo_enhanced_playcount;

static int g_failures = 0;
static int g_checks = 0;

#define CHECK(cond) do { ++g_checks; if (!(cond)) { ++g_failures; \
	std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } } while (0)

static const int64_t kNow = 1795900000;	// 2026-11-28

static exporter::TrackMeta track(const char *artist, const char *title, const char *album = "",
	const char *recordingMbid = "")
{
	exporter::TrackMeta t;
	t.artist = artist;
	t.title = title;
	t.album = album;
	t.recordingMbid = recordingMbid;
	t.durationMs = 200000;
	return t;
}

static const std::vector<exporter::TrackMeta> kTracks = {
	track("Khemmis", "Benediction Tones", "Khemmis", "8e8bce36-51e0-4d10-8be4-19a8931b73b1"),
	track("Bj\xC3\xB6rk, \"Quoted\"", "Joga"),
};
static const std::vector<exporter::Listen> kListens = {
	{1249513118, 0}, {1249600000, 1}, {1252000000, 0}, {1795897956, 1},
};

static void checkRoundTrip(const importer::ParseResult &r) {
	CHECK(r.ok);
	CHECK(r.skipped == 0);
	CHECK(r.listens.size() == kListens.size());
	if (r.listens.size() != kListens.size()) return;
	for (size_t i = 0; i < kListens.size(); i++) {
		const auto &got = r.listens[i];
		const auto &want = kTracks[kListens[i].track];
		CHECK(got.time == kListens[i].listenedAt);
		CHECK(got.artist == want.artist);
		CHECK(got.title == want.title);
		CHECK(got.album == want.album);
	}
}

static std::vector<importer::ImportedListen> sortedByTime(std::vector<importer::ImportedListen> v) {
	std::sort(v.begin(), v.end(), [](const auto &a, const auto &b) { return a.time < b.time; });
	return v;
}

// ---- ListenBrainz zip ----

static void test_lb_zip_round_trip() {
	std::ostringstream zip;
	exporter::writeListenBrainzZip(zip, kTracks, kListens, true, kNow);
	importer::ParseResult r = importer::parseListenBrainzZip(zip.str(), kNow);
	r.listens = sortedByTime(r.listens);
	checkRoundTrip(r);
	// recording MBID from additional_info (that's where our exporter writes it)
	CHECK(r.listens.size() == 4 && r.listens[0].recordingMbid == "8e8bce36-51e0-4d10-8be4-19a8931b73b1");
	CHECK(r.listens.size() == 4 && r.listens[1].recordingMbid.empty());
}

// Builds a zip (via the exporter's container writer) whose single month entry holds `jsonl`.
// The exporter only writes listens, so for hand-written JSONL we patch a stored listen out and
// test the JSONL line parser directly instead.
static void test_lb_jsonl_lines() {
	const std::string jsonl =
		// mbid_mapping takes precedence over additional_info; float listened_at
		"{\"listened_at\":1795369992.0,\"track_metadata\":{\"artist_name\":\"Kylesa\",\"track_name\":\"Long Gone\","
		"\"release_name\":\"Ultraviolet\",\"additional_info\":{\"recording_mbid\":\"submitted-id\"},"
		"\"mbid_mapping\":{\"recording_mbid\":\"mapped-id\"}}}\n"
		"\n"																		// blank line ignored
		"not json\n"																// malformed
		"{\"listened_at\":1795370155,\"track_metadata\":{\"artist_name\":\"Kylesa\"}}\n"	// no title
		"{\"listened_at\":0,\"track_metadata\":{\"artist_name\":\"A\",\"track_name\":\"T\"}}\n"	// implausible
		"{\"listened_at\":1795370155,\"track_metadata\":{\"artist_name\":\"A\",\"track_name\":\"T\"}}\r\n";	// CRLF
	importer::ParseResult r;
	importer::parseListenBrainzJsonl(jsonl, kNow, r);
	CHECK(r.listens.size() == 2);
	CHECK(r.skipped == 3);
	if (r.listens.size() == 2) {
		CHECK(r.listens[0].time == 1795369992);
		CHECK(r.listens[0].recordingMbid == "mapped-id");
		CHECK(r.listens[0].album == "Ultraviolet");
		CHECK(r.listens[1].title == "T" && r.listens[1].album.empty() && r.listens[1].recordingMbid.empty());
	}
}

static void test_lb_zip_rejects_non_zip() {
	importer::ParseResult r = importer::parseListenBrainzZip("this is not a zip file", kNow);
	CHECK(!r.ok);
	CHECK(!r.error.empty());
}

// ---- Pano Scrobbler ----

static void test_pano_round_trip() {
	std::ostringstream out;
	exporter::writePanoScrobbler(out, kTracks, kListens, true);
	checkRoundTrip(importer::parseJsonlListens(out.str(), kNow));
}

static void test_pano_edge_cases() {
	const std::string jsonl =
		"{\"timeMs\":1795897956499,\"track\":\"T\",\"artist\":\"A\"}\n"	// rounds down
		"{\"timeMs\":1795897956500,\"track\":\"T\",\"artist\":\"A\"}\n"	// rounds up
		"{\"track\":\"T\",\"artist\":\"A\"}\n"							// no timeMs
		"{\"timeMs\":1795897956000,\"artist\":\"A\"}\n"					// no track
		"{\"timeMs\":1795897956000,\"track\":\"T\"}\n"					// no artist
		"[1,2,3]\n";													// not an object
	importer::ParseResult r = importer::parseJsonlListens(jsonl, kNow);
	CHECK(r.ok);
	CHECK(r.listens.size() == 2);
	CHECK(r.skipped == 4);
	if (r.listens.size() == 2) {
		CHECK(r.listens[0].time == 1795897956);
		CHECK(r.listens[1].time == 1795897957);
	}
}

// ---- JSONL with ListenBrainz listen objects (accepted alongside Pano records) ----

static void test_jsonl_listenbrainz_round_trip() {
	std::ostringstream out;
	exporter::writeListenBrainz(out, kTracks, kListens, true);	// plain JSONL, as older exports wrote
	checkRoundTrip(importer::parseJsonlListens(out.str(), kNow));
}

static void test_jsonl_mixed_lines() {
	const std::string jsonl =
		// exact line from an earlier foo_enhanced_playcount JSONL export
		"{\"listened_at\":1795897956,\"track_metadata\":{\"artist_name\":\"Khemmis\",\"track_name\":\"Benediction Tones\","
		"\"release_name\":\"Khemmis\",\"additional_info\":{\"tracknumber\":\"08\",\"duration_ms\":323206,"
		"\"artist_mbids\":[\"425780ef-6214-41cb-a867-4a3aafd4c6e3\"]}}}\n"
		// Pano record
		"{\"timeMs\":1795898000000,\"track\":\"Joga\",\"artist\":\"Bjork\"}\n"
		// ListenBrainz export line with float time and server mapping
		"{\"listened_at\":1795369992.0,\"track_metadata\":{\"artist_name\":\"Kylesa\",\"track_name\":\"Long Gone\","
		"\"mbid_mapping\":{\"recording_mbid\":\"mapped-id\"}}}\n"
		// neither shape
		"{\"foo\":1}\n";
	importer::ParseResult r = importer::parseJsonlListens(jsonl, kNow);
	CHECK(r.ok);
	CHECK(r.listens.size() == 3);
	CHECK(r.skipped == 1);
	if (r.listens.size() == 3) {
		CHECK(r.listens[0].time == 1795897956 && r.listens[0].artist == "Khemmis" &&
			r.listens[0].title == "Benediction Tones" && r.listens[0].album == "Khemmis");
		CHECK(r.listens[1].time == 1795898000 && r.listens[1].title == "Joga");
		CHECK(r.listens[2].time == 1795369992 && r.listens[2].recordingMbid == "mapped-id");
	}
}

// ---- Libre.fm CSV ----

static void test_librefm_round_trip() {
	std::ostringstream out;
	exporter::writeLibreFm(out, kTracks, kListens);
	checkRoundTrip(importer::parseLibreFmCsv(out.str(), kNow));
}

static void test_librefm_real_layouts() {
	// Libre.fm export style: comment lines, then header; and ListenBrainz's test variant with
	// a userid column, mixed-case names and different column order.
	const std::string withComments =
		"# Data export from Libre.fm,,,\r\n"
		"# 2025-07-23 15:05:47 -0400,,,\r\n"
		"Artist,Track,Album,Time\r\n"
		"The Horrors,New Ice Age,Primary Colours,1690347960\r\n"
		"Sweet Garden,Altered State,,1690348225\r\n";
	importer::ParseResult a = importer::parseLibreFmCsv(withComments, kNow);
	CHECK(a.ok && a.listens.size() == 2 && a.skipped == 0);
	if (a.listens.size() == 2) {
		CHECK(a.listens[0].artist == "The Horrors" && a.listens[0].title == "New Ice Age");
		CHECK(a.listens[1].album.empty() && a.listens[1].time == 1690348225);
	}

	const std::string reordered =
		"userid,Artist,track,Album,time\n"
		"1,Vega Trails,\"Old Friend; The Sea\",Sierra Tracks,1760532855\n"
		"1,\"Comma, Inc\",\"Say \"\"Hi\"\"\",,1760532900\n"
		"1,Bad,Row,,notanumber\n"		// bad time
		"1,Short\n"						// missing columns
		"\n";							// blank
	importer::ParseResult b = importer::parseLibreFmCsv(reordered, kNow);
	CHECK(b.ok && b.listens.size() == 2 && b.skipped == 2);
	if (b.listens.size() == 2) {
		CHECK(b.listens[0].title == "Old Friend; The Sea" && b.listens[0].album == "Sierra Tracks");
		CHECK(b.listens[1].artist == "Comma, Inc" && b.listens[1].title == "Say \"Hi\"");
	}
}

static void test_librefm_quoted_newline() {
	const std::string csv = "Artist,Track,Album,Time\n\"Multi\nLine\",T,,1760532855\n";
	importer::ParseResult r = importer::parseLibreFmCsv(csv, kNow);
	CHECK(r.listens.size() == 1 && r.listens[0].artist == "Multi\nLine");
}

static void test_librefm_no_header() {
	importer::ParseResult r = importer::parseLibreFmCsv("The Horrors,New Ice Age,Primary Colours,1690347960\n", kNow);
	CHECK(!r.ok);
	CHECK(!r.error.empty());
}

// ---- matching helpers ----

static void test_normalize_match_text() {
	using importer::normalizeMatchText;
	CHECK(normalizeMatchText("AC/DC") == normalizeMatchText("ac dc"));
	CHECK(normalizeMatchText("Don't Stop") == normalizeMatchText("dont stop") ||
		normalizeMatchText("Don't Stop") == normalizeMatchText("don t stop"));
	CHECK(normalizeMatchText("  Hello,   World!  ") == "hello world");
	CHECK(normalizeMatchText("Simon & Garfunkel") == "simon & garfunkel");	// & kept, like fieldsEq
	CHECK(normalizeMatchText("Song (Live)") == "song (live)");				// parentheses kept
	CHECK(normalizeMatchText("...") == "...");								// all punctuation: unchanged
	CHECK(normalizeMatchText("Bj\xC3\xB6rk") == "bj\xC3\xB6rk");				// non-ASCII untouched
	CHECK(normalizeMatchText("") == "");
}

typedef std::vector<int64_t> Times;

static void test_merge_recorded_plays() {
	using importer::mergeRecordedPlays;
	// Arguments: imported plays (start times), stored scrobbles (start + 61s), stored foobar2000
	// plays (counted ~61s after the start, or at the end of a shorter track), track length.

	// each source alone, as start times
	CHECK((mergeRecordedPlays({1000}, {}, {}, 300) == Times{1000}));
	CHECK((mergeRecordedPlays({}, {1061}, {}, 300) == Times{1000}));
	CHECK((mergeRecordedPlays({}, {}, {5061, 1061}, 300) == Times{1000, 5000}));
	CHECK((mergeRecordedPlays({}, {}, {1045}, 45) == Times{1000}));	// counted at the end of a short track
	CHECK(mergeRecordedPlays({}, {}, {}, 300).empty());

	// the same listen from several sources counts once, at the imported time
	CHECK((mergeRecordedPlays({1000}, {1061}, {}, 300) == Times{1000}));
	CHECK((mergeRecordedPlays({998}, {1061}, {}, 300) == Times{998}));	// imported wins over a later scrobble
	CHECK((mergeRecordedPlays({1000}, {}, {1061}, 300) == Times{1000}));
	CHECK((mergeRecordedPlays({}, {1061}, {1061}, 300) == Times{1000}));
	CHECK((mergeRecordedPlays({1000}, {1061}, {1061}, 300) == Times{1000}));

	// the same scrobble stored at legacy offsets (+0, +60, +61) counts once, latest kept
	CHECK((mergeRecordedPlays({}, {1000, 1060, 1061}, {}, 300) == Times{1000}));

	// near-duplicate imported plays count once; back-to-back plays of a short track don't collapse
	CHECK((mergeRecordedPlays({1000, 1001}, {}, {}, 300) == Times{1001}));
	CHECK((mergeRecordedPlays({1000, 1045}, {}, {}, 45) == Times{1000, 1045}));

	// unmatched foobar2000 plays are kept, at their start time
	CHECK((mergeRecordedPlays({1000}, {}, {1061, 5061}, 300) == Times{1000, 5000}));
	// each listen absorbs at most one foobar2000 play
	CHECK((mergeRecordedPlays({1000}, {}, {1061, 1071}, 300) == Times{1000, 1010}));
	// a short track played twice, scrobbled twice: two plays
	CHECK((mergeRecordedPlays({1000, 1045}, {}, {1045, 1090}, 45) == Times{1000, 1045}));
	// paused two minutes before being counted: still the same listen
	CHECK((mergeRecordedPlays({1000}, {}, {1181}, 300) == Times{1000}));
	// counted after the listen's window (length + 60s): a separate play
	CHECK((mergeRecordedPlays({1000}, {}, {1461}, 300) == Times{1000, 1400}));

	// unknown length: 61s foobar2000 offset, no length condition on collapsing
	CHECK((mergeRecordedPlays({1000}, {1061}, {1061}, 0) == Times{1000}));
}

static void test_merge_times() {
	std::vector<int64_t> existing = {100, 300};
	CHECK(importer::mergeTimes(existing, {300, 200, 200, 400}) == 2);
	CHECK((existing == std::vector<int64_t>{100, 200, 300, 400}));
	CHECK(importer::mergeTimes(existing, {100, 400}) == 0);
	std::vector<int64_t> empty;
	CHECK(importer::mergeTimes(empty, {5, 1, 5}) == 2);
	CHECK((empty == std::vector<int64_t>{1, 5}));
}

int main() {
	test_lb_zip_round_trip();
	test_lb_jsonl_lines();
	test_lb_zip_rejects_non_zip();
	test_pano_round_trip();
	test_pano_edge_cases();
	test_jsonl_listenbrainz_round_trip();
	test_jsonl_mixed_lines();
	test_librefm_round_trip();
	test_librefm_real_layouts();
	test_librefm_quoted_newline();
	test_librefm_no_header();
	test_normalize_match_text();
	test_merge_times();
	test_merge_recorded_plays();

	std::printf("%d checks, %d failures\n", g_checks, g_failures);
	return g_failures ? 1 : 0;
}
