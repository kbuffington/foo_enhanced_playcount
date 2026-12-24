// Standalone tests for ExportCore (no foobar2000 dependencies).
// Build & run: tests\run_tests.bat
#include "../src/ExportCore.h"
#include "../src/miniz_config.h"
#include <cstdio>
#include <sstream>
#include <string>
#include <vector>

using namespace foo_enhanced_playcount::exporter;

static int g_failures = 0;
static int g_checks = 0;

#define CHECK(cond) do { ++g_checks; if (!(cond)) { ++g_failures; \
	std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } } while (0)

static bool contains(const std::string &haystack, const std::string &needle) {
	return haystack.find(needle) != std::string::npos;
}

typedef std::vector<int64_t> Times;

static void test_foobar_only() {
	Times r = collectPlays({300, 100, 200}, {150}, true, false, 180, DateRange());
	CHECK((r == Times{100, 200, 300}));
}

static void test_lastfm_only() {
	Times r = collectPlays({100}, {500, 400}, false, true, 180, DateRange());
	CHECK((r == Times{400, 500}));
}

static void test_neither() {
	Times r = collectPlays({100}, {500}, false, false, 180, DateRange());
	CHECK(r.empty());
}

static void test_merge_drops_duplicate_within_window() {
	// scrobble at 1000, track 180s long -> window [1000, 1240]
	Times r = collectPlays({1060}, {1000}, true, true, 180, DateRange());
	CHECK((r == Times{1000}));
	r = collectPlays({1240}, {1000}, true, true, 180, DateRange());
	CHECK((r == Times{1000}));
	r = collectPlays({1000}, {1000}, true, true, 180, DateRange());
	CHECK((r == Times{1000}));
}

static void test_merge_keeps_plays_outside_window() {
	Times r = collectPlays({1241}, {1000}, true, true, 180, DateRange());
	CHECK((r == Times{1000, 1241}));
	r = collectPlays({939}, {1000}, true, true, 180, DateRange());
	CHECK((r == Times{939, 1000}));
}

static void test_merge_play_shortly_before_scrobble() {
	// foobar plays can be stamped at (or just before) the track start, e.g. older/imported plays
	Times r = collectPlays({940}, {1000}, true, true, 180, DateRange());
	CHECK((r == Times{1000}));
	// Real-world case: foobar play 1s after the scrobble's start time
	r = collectPlays({1249513119}, {1249513118}, true, true, 300, DateRange());
	CHECK((r == Times{1249513118}));
}

static void test_legacy_duplicate_scrobbles_collapse() {
	// Same scrobble stored by component versions with +0s and +60s offsets (real data)
	Times r = collectPlays({}, {1249513058, 1249513118}, false, true, 300, DateRange());
	CHECK((r == Times{1249513118}));
	// +60s and +61s offsets: 1s apart
	r = collectPlays({}, {1000, 1001}, false, true, 300, DateRange());
	CHECK((r == Times{1001}));
	// all three generations of the same scrobble
	r = collectPlays({}, {1000, 1060, 1061}, false, true, 300, DateRange());
	CHECK((r == Times{1061}));
	// genuine repeat plays more than 61s apart are kept
	r = collectPlays({}, {1000, 1062}, false, true, 60, DateRange());
	CHECK((r == Times{1000, 1062}));
	// short track played twice back to back: gap not shorter than the track, so both kept
	r = collectPlays({}, {1000, 1045}, false, true, 45, DateRange());
	CHECK((r == Times{1000, 1045}));
	// collapse also applies before merging with foobar plays
	r = collectPlays({1119}, {1058, 1118}, true, true, 300, DateRange());
	CHECK((r == Times{1118}));
}

static void test_identical_foobar_plays_collapse() {
	// the same play can appear in records of two copies of a track (combined by the caller)
	Times r = collectPlays({100, 100, 200}, {}, true, false, 180, DateRange());
	CHECK((r == Times{100, 200}));
}

static void test_merge_zero_length_uses_slack_only() {
	Times r = collectPlays({1060}, {1000}, true, true, 0, DateRange());
	CHECK((r == Times{1000}));
	r = collectPlays({1061}, {1000}, true, true, 0, DateRange());
	CHECK((r == Times{1000, 1061}));
}

static void test_merge_scrobble_absorbs_only_one_play() {
	Times r = collectPlays({1010, 1020}, {1000}, true, true, 180, DateRange());
	CHECK((r == Times{1000, 1020}));
}

static void test_merge_multiple() {
	Times r = collectPlays({1060, 5060, 9000}, {1000, 5000}, true, true, 180, DateRange());
	CHECK((r == Times{1000, 5000, 9000}));
}

static void test_merge_before_range_filter() {
	// Scrobble just before range start, its foobar duplicate inside range: the duplicate is
	// still removed and the scrobble is out of range, so nothing is exported.
	DateRange range;
	range.from = 1050;
	Times r = collectPlays({1060}, {1000}, true, true, 180, range);
	CHECK(r.empty());
}

static void test_foobar_play_start_offset() {
	CHECK(foobarPlayStartOffset(231) == 61);
	CHECK(foobarPlayStartOffset(61) == 61);
	CHECK(foobarPlayStartOffset(45) == 45);	// counted at the end of a short track
	CHECK(foobarPlayStartOffset(0) == 61);	// unknown length
	CHECK(foobarPlayStartOffset(-1) == 61);
}

// A foobar play shifted back to its start time still merges with the scrobble of that listen.
static void test_merge_shifted_foobar_play() {
	const int64_t start = 1798060707;
	Times r = collectPlays({start + 61 - foobarPlayStartOffset(231)}, {start}, true, true, 231, DateRange());
	CHECK(r == Times({start}));
}

static void test_range() {
	Times plays = {100, 200, 300, 400};
	DateRange from;
	from.from = 200;
	CHECK((collectPlays(plays, {}, true, false, 0, from) == Times{200, 300, 400}));
	DateRange to;
	to.to = 300;
	CHECK((collectPlays(plays, {}, true, false, 0, to) == Times{100, 200, 300}));
	DateRange both;
	both.from = 200;
	both.to = 300;
	CHECK((collectPlays(plays, {}, true, false, 0, both) == Times{200, 300}));
	CHECK((collectPlays(plays, {}, true, false, 0, DateRange()) == plays));
}

static uint64_t unixToFileTime(int64_t t) {
	return (uint64_t)t * 10000000ULL + 116444736000000000ULL;
}

static void test_plausible_unix_time() {
	const int64_t now = 1795900000;	// 2026-11-28
	int64_t t = -1;
	CHECK(plausibleUnixTime(unixToFileTime(1249513118), now, t) && t == 1249513118);
	// rounds to the nearest second like pfc::fileTimeWtoU
	CHECK(plausibleUnixTime(unixToFileTime(1249513118) + 5000000, now, t) && t == 1249513119);
	// filetimestamp_invalid (0) and other pre-1970 values seen in real records
	CHECK(!plausibleUnixTime(0, now, t));
	CHECK(!plausibleUnixTime(12875448384ULL, now, t));
	CHECK(!plausibleUnixTime(21465448384ULL, now, t));
	// before 2002-01-01
	CHECK(!plausibleUnixTime(unixToFileTime(kEarliestPlausibleListen - 1), now, t));
	CHECK(plausibleUnixTime(unixToFileTime(kEarliestPlausibleListen), now, t));
	// future: up to one day of clock skew is allowed
	CHECK(plausibleUnixTime(unixToFileTime(now + kFutureToleranceSeconds), now, t));
	CHECK(!plausibleUnixTime(unixToFileTime(now + kFutureToleranceSeconds + 1), now, t));
	CHECK(!plausibleUnixTime(0xFFFFFFFFFFFFFFFFULL, now, t));
}

static void test_sort_listens() {
	std::vector<Listen> l = {{300, 0}, {100, 1}, {200, 0}};
	sortListens(l);
	CHECK(l[0].listenedAt == 100 && l[1].listenedAt == 200 && l[2].listenedAt == 300);
}

static TrackMeta fullTrack() {
	TrackMeta t;
	t.artist = "Artist \"Q\"";
	t.title = "Title";
	t.album = "Album";
	t.tracknumber = "3";
	t.durationMs = 245000;
	t.recordingMbid = "rec-id";
	t.releaseMbid = "rel-id";
	t.artistMbids = {"a1", "a2"};
	return t;
}

static void test_listenbrainz_full() {
	std::ostringstream out;
	writeListenBrainz(out, {fullTrack()}, {{1700000000, 0}}, true);
	std::string s = out.str();
	CHECK(s.front() == '{' && s.back() == '\n');
	CHECK(s.find('\n') == s.size() - 1);	// exactly one line
	CHECK(contains(s, "\"listened_at\":1700000000"));
	CHECK(contains(s, "\"artist_name\":\"Artist \\\"Q\\\"\""));
	CHECK(contains(s, "\"track_name\":\"Title\""));
	CHECK(contains(s, "\"release_name\":\"Album\""));
	CHECK(contains(s, "\"tracknumber\":\"3\""));
	CHECK(contains(s, "\"duration_ms\":245000"));
	CHECK(contains(s, "\"recording_mbid\":\"rec-id\""));
	CHECK(contains(s, "\"release_mbid\":\"rel-id\""));
	CHECK(contains(s, "\"artist_mbids\":[\"a1\",\"a2\"]"));
	CHECK(contains(s, "\"media_player\":\"foobar2000\""));
	CHECK(!contains(s, "submission_client"));
}

static void test_listenbrainz_omits_missing() {
	TrackMeta t;
	t.artist = "A";
	t.title = "T";
	std::ostringstream out;
	writeListenBrainz(out, {t}, {{1, 0}, {2, 0}}, false);
	std::string s = out.str();
	CHECK(!contains(s, "release_name"));
	CHECK(!contains(s, "tracknumber"));
	CHECK(!contains(s, "duration_ms"));
	CHECK(!contains(s, "mbid"));
	CHECK(!contains(s, "media_player"));
	CHECK(!contains(s, "additional_info"));	// nothing to put in it
	CHECK(contains(s, "\"listened_at\":1"));
	CHECK(contains(s, "}\n{"));	// one listen per line
	CHECK(s.front() == '{' && s.back() == '\n');
	CHECK(!contains(s, "["));
}

static void test_listenbrainz_empty() {
	std::ostringstream out;
	writeListenBrainz(out, {}, {}, true);
	CHECK(out.str().empty());
}

static void test_listenbrainz_utf8() {
	TrackMeta t;
	t.artist = "Bj\xC3\xB6rk";	// Björk
	t.title = "T";
	std::ostringstream out;
	writeListenBrainz(out, {t}, {{1, 0}}, false);
	CHECK(contains(out.str(), "Bj\xC3\xB6rk"));
}

static void test_listenbrainz_media_player_option() {
	std::ostringstream off, on;
	writeListenBrainz(off, {fullTrack()}, {{1, 0}}, false);
	writeListenBrainz(on, {fullTrack()}, {{1, 0}}, true);
	CHECK(!contains(off.str(), "media_player"));
	CHECK(contains(off.str(), "\"additional_info\":{\"tracknumber\""));
	CHECK(contains(on.str(), "\"media_player\":\"foobar2000\""));
	TrackMeta bare;
	bare.artist = "A";
	bare.title = "T";
	std::ostringstream bareOn;
	writeListenBrainz(bareOn, {bare}, {{1, 0}}, true);
	CHECK(contains(bareOn.str(), "\"additional_info\":{\"media_player\":\"foobar2000\"}"));
}

static void test_pano_scrobbler() {
	std::ostringstream out;
	TrackMeta bare;
	bare.artist = "A";
	bare.title = "T";
	writePanoScrobbler(out, {fullTrack(), bare}, {{1700000000, 0}, {1700000500, 1}}, false);
	CHECK(out.str() ==
		"{\"timeMs\":1700000000000,\"track\":\"Title\",\"artist\":\"Artist \\\"Q\\\"\",\"album\":\"Album\",\"durationMs\":245000}\n"
		"{\"timeMs\":1700000500000,\"track\":\"T\",\"artist\":\"A\"}\n");
	std::ostringstream withPlayer;
	writePanoScrobbler(withPlayer, {bare}, {{1, 0}}, true);
	CHECK(withPlayer.str() == "{\"timeMs\":1000,\"track\":\"T\",\"artist\":\"A\",\"mediaPlayerName\":\"foobar2000\"}\n");
}

static void test_utc_year_month() {
	int y = 0, m = 0;
	utcYearMonth(0, y, m);
	CHECK(y == 1970 && m == 1);
	utcYearMonth(1249513118, y, m);			// 2009-08-05
	CHECK(y == 2009 && m == 8);
	utcYearMonth(951782400, y, m);			// 2000-02-29 00:00:00
	CHECK(y == 2000 && m == 2);
	utcYearMonth(1709251199, y, m);			// 2024-02-29 23:59:59
	CHECK(y == 2024 && m == 2);
	utcYearMonth(1709251200, y, m);			// 2024-03-01 00:00:00
	CHECK(y == 2024 && m == 3);
	utcYearMonth(1798761599, y, m);			// 2026-12-31 23:59:59
	CHECK(y == 2026 && m == 12);
}

static void test_crc32() {
	CHECK(crc32("123456789", 9) == 0xCBF43926u);	// standard check value
	CHECK(crc32("", 0) == 0);
}

static uint32_t rd32(const std::string &s, size_t at) {
	return (uint32_t)(unsigned char)s[at] | ((uint32_t)(unsigned char)s[at + 1] << 8) |
		((uint32_t)(unsigned char)s[at + 2] << 16) | ((uint32_t)(unsigned char)s[at + 3] << 24);
}

static uint16_t rd16(const std::string &s, size_t at) {
	return (uint16_t)((unsigned char)s[at] | ((unsigned char)s[at + 1] << 8));
}

static void test_listenbrainz_zip() {
	TrackMeta bare;
	bare.artist = "A";
	bare.title = "T";
	// 2009-08 (two listens), 2009-09, 2024-02
	std::vector<Listen> listens = {{1249513118, 0}, {1249600000, 0}, {1252000000, 0}, {1709164800, 0}};
	std::ostringstream out;
	writeListenBrainzZip(out, {bare}, listens, false, 1795900000);
	const std::string z = out.str();

	// end of central directory: 3 entries, one per month
	const size_t eocd = z.size() - 22;
	CHECK(rd32(z, eocd) == 0x06054b50u);
	CHECK(rd16(z, eocd + 8) == 3 && rd16(z, eocd + 10) == 3);
	const uint32_t cdSize = rd32(z, eocd + 12), cdOffset = rd32(z, eocd + 16);
	CHECK(cdOffset + cdSize == eocd);

	// first local entry: listens/2009/8.jsonl, deflated; CRC/size are of its two lines, and the
	// compressed bytes inflate back to them
	CHECK(rd32(z, 0) == 0x04034b50u);
	CHECK(rd16(z, 4) == 20);	// version needed: 2.0 (deflate)
	CHECK(rd16(z, 8) == 8);		// method: deflate
	const uint16_t nameLen = rd16(z, 26);
	CHECK(z.substr(30, nameLen) == "listens/2009/8.jsonl");
	std::ostringstream expected;
	writeListenBrainz(expected, {bare}, {listens[0], listens[1]}, false);
	const std::string data = expected.str();
	const uint32_t compSize = rd32(z, 18);
	CHECK(rd32(z, 22) == data.size());
	CHECK(rd32(z, 14) == crc32(data.data(), data.size()));
	size_t outLen = 0;
	void *inflated = tinfl_decompress_mem_to_heap(z.data() + 30 + nameLen, compSize, &outLen, 0);
	CHECK(inflated != nullptr);
	if (inflated) {
		CHECK(std::string((const char *)inflated, outLen) == data);
		mz_free(inflated);
	}
	// the central directory entry agrees with the local header
	CHECK(rd32(z, cdOffset) == 0x02014b50u);
	CHECK(rd16(z, cdOffset + 10) == 8);
	CHECK(rd32(z, cdOffset + 20) == compSize && rd32(z, cdOffset + 24) == data.size());
	CHECK(rd32(z, cdOffset + 42) == 0);	// local header offset of the first entry

	CHECK(contains(z, "listens/2009/9.jsonl"));
	CHECK(contains(z, "listens/2024/2.jsonl"));
	CHECK(!contains(z, "listens/2009/08.jsonl"));
}

static void test_listenbrainz_zip_compresses() {
	TrackMeta t = fullTrack();
	std::vector<Listen> listens;
	for (int i = 0; i < 2000; i++) listens.push_back({1249513118 + i * 300, 0});	// ~1 week, 2 months
	std::ostringstream plain, zipped;
	writeListenBrainz(plain, {t}, listens, true);
	writeListenBrainzZip(zipped, {t}, listens, true, 1795900000);
	CHECK(zipped.str().size() * 5 < plain.str().size());	// repetitive JSONL shrinks a lot
}

static void test_librefm_csv() {
	// Matches Libre.fm's own export (Artist,Track,Album,Time), which ListenBrainz imports
	TrackMeta t = fullTrack();			// artist contains quotes
	t.title = "Line\r\nBreak, Comma";
	TrackMeta bare;
	bare.artist = "A";
	bare.title = "T";
	TrackMeta tab;
	tab.artist = "Tab\tArtist";
	tab.title = "Plain";
	tab.album = "Bj\xC3\xB6rk";
	std::ostringstream out;
	writeLibreFm(out, {t, bare, tab}, {{100, 0}, {200, 1}, {300, 2}});
	CHECK(out.str() ==
		"Artist,Track,Album,Time\n"
		"\"Artist \"\"Q\"\"\",\"Line  Break, Comma\",Album,100\n"
		"A,T,,200\n"
		"Tab\tArtist,Plain,Bj\xC3\xB6rk,300\n");
	CHECK(!contains(out.str(), "rec-id"));	// MBIDs aren't part of Libre.fm's export
}

static void test_librefm_csv_header_only_when_listens() {
	std::ostringstream out;
	writeLibreFm(out, {}, {});
	CHECK(out.str() == "Artist,Track,Album,Time\n");
}

int main() {
	test_foobar_only();
	test_lastfm_only();
	test_neither();
	test_merge_drops_duplicate_within_window();
	test_merge_keeps_plays_outside_window();
	test_merge_zero_length_uses_slack_only();
	test_identical_foobar_plays_collapse();
	test_legacy_duplicate_scrobbles_collapse();
	test_merge_play_shortly_before_scrobble();
	test_merge_scrobble_absorbs_only_one_play();
	test_merge_multiple();
	test_merge_before_range_filter();
	test_foobar_play_start_offset();
	test_merge_shifted_foobar_play();
	test_range();
	test_plausible_unix_time();
	test_sort_listens();
	test_listenbrainz_full();
	test_listenbrainz_omits_missing();
	test_listenbrainz_empty();
	test_listenbrainz_utf8();
	test_listenbrainz_media_player_option();
	test_pano_scrobbler();
	test_utc_year_month();
	test_crc32();
	test_listenbrainz_zip();
	test_listenbrainz_zip_compresses();
	test_librefm_csv();
	test_librefm_csv_header_only_when_listens();

	std::printf("%d checks, %d failures\n", g_checks, g_failures);
	return g_failures ? 1 : 0;
}
