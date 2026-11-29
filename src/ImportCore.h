#pragma once
// Pure import parsing and matching helpers with no foobar2000 dependencies, so they can be
// unit tested standalone (see tests/ImportCoreTests.cpp). All times are Unix seconds.
#include <cstdint>
#include <string>
#include <vector>

namespace foo_enhanced_playcount {
namespace importer {

	struct ImportedListen {
		int64_t time = 0;
		std::string artist;
		std::string title;
		std::string album;
		std::string recordingMbid;	// empty if unknown
	};

	struct ParseResult {
		bool ok = true;					// false: the file as a whole couldn't be read (see error)
		std::string error;
		std::vector<ImportedListen> listens;
		size_t skipped = 0;				// malformed lines, missing artist/title, implausible times
	};

	// ListenBrainz export archive: every *.jsonl entry, one listen object per line. The recording
	// MBID comes from track_metadata.mbid_mapping, else track_metadata.additional_info.
	ParseResult parseListenBrainzZip(const std::string &zipBytes, int64_t nowUnix);

	// The JSONL line parser used for each zip entry; appends to `result`.
	void parseListenBrainzJsonl(const std::string &jsonl, int64_t nowUnix, ParseResult &result);

	// JSONL with one listen per line, either a Pano Scrobbler record
	// ({"timeMs":..., "track":..., "artist":..., "album":...}) or a ListenBrainz listen object
	// ({"listened_at":..., "track_metadata":{...}}), detected per line.
	ParseResult parseJsonlListens(const std::string &jsonl, int64_t nowUnix);

	// Libre.fm CSV export: header with (case-insensitive) Time, Artist, Track and optionally Album
	// columns, possibly after comment lines and with extra columns; RFC 4180 quoting.
	ParseResult parseLibreFmCsv(const std::string &csv, int64_t nowUnix);

	// Normalizes text for name matching, like fieldsEq() in lastfm.cpp: if the text contains
	// anything other than punctuation and spaces, runs of punctuation/whitespace become single
	// spaces (keeping '&', '(' and ')') and leading/trailing ones are dropped. ASCII letters are
	// lowercased; other bytes are left alone (callers lowercase Unicode text beforehand).
	std::string normalizeMatchText(const std::string &text);

	// Merges `incoming` into `existing` (sorted, unique), skipping times already present.
	// Returns how many were added. `existing` stays sorted and unique.
	size_t mergeTimes(std::vector<int64_t> &existing, std::vector<int64_t> incoming);

} // namespace importer
} // namespace foo_enhanced_playcount
