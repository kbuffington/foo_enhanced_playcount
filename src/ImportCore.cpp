#include "ImportCore.h"
#include "ExportCore.h"
#include "miniz_config.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include "rapidjson/document.h"

namespace foo_enhanced_playcount {
namespace importer {

namespace {

	bool plausible(int64_t t, int64_t nowUnix) {
		return t >= exporter::kEarliestPlausibleListen && t <= nowUnix + exporter::kFutureToleranceSeconds;
	}

	// Reads a numeric JSON value (int or float) as int64, rounding to the nearest unit.
	bool numberAsInt64(const rapidjson::Value &v, double scale, int64_t &out) {
		if (v.IsInt64()) {
			out = scale == 1.0 ? v.GetInt64() : (int64_t)std::llround((double)v.GetInt64() / scale);
			return true;
		}
		if (v.IsNumber()) {
			const double d = v.GetDouble() / scale;
			if (!std::isfinite(d) || d < -9.0e15 || d > 9.0e15) return false;
			out = (int64_t)std::llround(d);
			return true;
		}
		return false;
	}

	std::string stringMember(const rapidjson::Value &obj, const char *name) {
		if (!obj.IsObject()) return std::string();
		auto it = obj.FindMember(name);
		if (it == obj.MemberEnd() || !it->value.IsString()) return std::string();
		return std::string(it->value.GetString(), it->value.GetStringLength());
	}

	const rapidjson::Value *objectMember(const rapidjson::Value &obj, const char *name) {
		if (!obj.IsObject()) return nullptr;
		auto it = obj.FindMember(name);
		if (it == obj.MemberEnd() || !it->value.IsObject()) return nullptr;
		return &it->value;
	}

	// Calls fn(line) for each line, without the trailing CR/LF. Blank lines are not passed.
	template <typename Fn>
	void forEachLine(const std::string &text, Fn fn) {
		size_t start = 0;
		while (start < text.size()) {
			size_t end = text.find('\n', start);
			if (end == std::string::npos) end = text.size();
			size_t len = end - start;
			if (len && text[start + len - 1] == '\r') len--;
			const std::string line = text.substr(start, len);
			if (line.find_first_not_of(" \t") != std::string::npos) fn(line);
			start = end + 1;
		}
	}

	void addIfValid(ParseResult &result, ImportedListen listen, int64_t nowUnix) {
		if (listen.artist.empty() || listen.title.empty() || !plausible(listen.time, nowUnix)) {
			result.skipped++;
			return;
		}
		result.listens.push_back(std::move(listen));
	}

	// RFC 4180 parser: splits the whole text into rows of fields (quoted fields may contain
	// commas, doubled quotes and line breaks). CRLF and LF line endings are both accepted.
	std::vector<std::vector<std::string>> parseCsvRows(const std::string &text) {
		std::vector<std::vector<std::string>> rows;
		std::vector<std::string> row;
		std::string field;
		bool inQuotes = false, fieldStarted = false;
		auto endField = [&]() { row.push_back(field); field.clear(); fieldStarted = false; };
		auto endRow = [&]() { endField(); rows.push_back(row); row.clear(); };
		for (size_t i = 0; i < text.size(); i++) {
			const char c = text[i];
			if (inQuotes) {
				if (c == '"') {
					if (i + 1 < text.size() && text[i + 1] == '"') { field += '"'; i++; }
					else inQuotes = false;
				} else {
					field += c;
				}
			} else if (c == '"' && !fieldStarted) {
				inQuotes = true;
				fieldStarted = true;
			} else if (c == ',') {
				endField();
			} else if (c == '\n' || c == '\r') {
				if (c == '\r' && i + 1 < text.size() && text[i + 1] == '\n') i++;
				endRow();
			} else {
				field += c;
				fieldStarted = true;
			}
		}
		if (!field.empty() || !row.empty() || fieldStarted) endRow();
		return rows;
	}

	std::string lowerAscii(std::string s) {
		for (char &c : s) c = (char)std::tolower((unsigned char)c);
		return s;
	}

	std::string trimSpacesAndQuotes(const std::string &s) {
		const size_t b = s.find_first_not_of(" \"");
		if (b == std::string::npos) return std::string();
		const size_t e = s.find_last_not_of(" \"");
		return s.substr(b, e - b + 1);
	}

	bool endsWithNoCase(const std::string &s, const char *suffix) {
		const std::string suf(suffix);
		return s.size() >= suf.size() && lowerAscii(s.substr(s.size() - suf.size())) == suf;
	}

	// ListenBrainz listen object: {"listened_at":..., "track_metadata":{...}}. False if it isn't one.
	bool readLbListenObject(const rapidjson::Value &d, ImportedListen &listen) {
		auto at = d.FindMember("listened_at");
		const rapidjson::Value *md = objectMember(d, "track_metadata");
		if (at == d.MemberEnd() || !md || !numberAsInt64(at->value, 1.0, listen.time)) return false;
		listen.artist = stringMember(*md, "artist_name");
		listen.title = stringMember(*md, "track_name");
		listen.album = stringMember(*md, "release_name");
		if (const rapidjson::Value *mapping = objectMember(*md, "mbid_mapping")) {
			listen.recordingMbid = stringMember(*mapping, "recording_mbid");
		}
		if (listen.recordingMbid.empty()) {
			if (const rapidjson::Value *info = objectMember(*md, "additional_info")) {
				listen.recordingMbid = stringMember(*info, "recording_mbid");
			}
		}
		return true;
	}

	// Pano Scrobbler record: {"timeMs":..., "track":..., "artist":..., "album":...}. False if it isn't one.
	bool readPanoListen(const rapidjson::Value &d, ImportedListen &listen) {
		auto timeMs = d.FindMember("timeMs");
		if (timeMs == d.MemberEnd() || !numberAsInt64(timeMs->value, 1000.0, listen.time)) return false;
		listen.title = stringMember(d, "track");
		listen.artist = stringMember(d, "artist");
		listen.album = stringMember(d, "album");
		return true;
	}

	// Parses each line as a JSON object and reads it with `read`; unreadable lines are skipped.
	template <typename Read>
	void parseJsonLines(const std::string &jsonl, int64_t nowUnix, ParseResult &result, Read read) {
		forEachLine(jsonl, [&](const std::string &line) {
			rapidjson::Document d;
			d.Parse(line.c_str(), line.size());
			ImportedListen listen;
			if (d.HasParseError() || !d.IsObject() || !read(d, listen)) {
				result.skipped++;
				return;
			}
			addIfValid(result, std::move(listen), nowUnix);
		});
	}

} // namespace

	bool readListenBrainzListen(const rapidjson::Value &obj, ImportedListen &listen) {
		return obj.IsObject() && readLbListenObject(obj, listen);
	}

	bool isValidListen(const ImportedListen &listen, int64_t nowUnix) {
		return !listen.artist.empty() && !listen.title.empty() && plausible(listen.time, nowUnix);
	}

	void parseListenBrainzJsonl(const std::string &jsonl, int64_t nowUnix, ParseResult &result) {
		parseJsonLines(jsonl, nowUnix, result, readLbListenObject);
	}

	ParseResult parseListenBrainzZip(const std::string &zipBytes, int64_t nowUnix) {
		ParseResult result;
		mz_zip_archive zip = {};
		if (!mz_zip_reader_init_mem(&zip, zipBytes.data(), zipBytes.size(), 0)) {
			result.ok = false;
			result.error = "The file is not a valid zip archive.";
			return result;
		}
		size_t jsonlFiles = 0;
		const mz_uint count = mz_zip_reader_get_num_files(&zip);
		for (mz_uint i = 0; i < count; i++) {
			mz_zip_archive_file_stat stat;
			if (!mz_zip_reader_file_stat(&zip, i, &stat) || stat.m_is_directory) continue;
			if (!endsWithNoCase(stat.m_filename, ".jsonl")) continue;
			jsonlFiles++;
			size_t size = 0;
			void *data = mz_zip_reader_extract_to_heap(&zip, i, &size, 0);
			if (!data) {
				result.ok = false;
				result.error = std::string("Unable to read ") + stat.m_filename + " from the archive.";
				break;
			}
			const std::string text(static_cast<const char *>(data), size);
			mz_free(data);
			parseListenBrainzJsonl(text, nowUnix, result);
		}
		mz_zip_reader_end(&zip);
		if (result.ok && jsonlFiles == 0) {
			result.ok = false;
			result.error = "The archive doesn't contain any .jsonl listen files.";
		}
		return result;
	}

	ParseResult parseJsonlListens(const std::string &jsonl, int64_t nowUnix) {
		ParseResult result;
		parseJsonLines(jsonl, nowUnix, result, [](const rapidjson::Value &d, ImportedListen &listen) {
			// Detected per line, so files mixing both shapes work too
			return d.HasMember("listened_at") ? readLbListenObject(d, listen) : readPanoListen(d, listen);
		});
		return result;
	}

	ParseResult parseLibreFmCsv(const std::string &csv, int64_t nowUnix) {
		ParseResult result;
		// Find the header line the way ListenBrainz's importer does: the first line whose
		// comma-separated names include time, artist and track.
		size_t headerEnd = std::string::npos;
		std::vector<std::string> columns;
		size_t start = 0;
		while (start < csv.size()) {
			size_t end = csv.find('\n', start);
			if (end == std::string::npos) end = csv.size();
			std::string line = csv.substr(start, end - start);
			if (!line.empty() && line.back() == '\r') line.pop_back();
			std::vector<std::string> names;
			size_t p = 0;
			while (true) {
				const size_t comma = line.find(',', p);
				names.push_back(lowerAscii(trimSpacesAndQuotes(line.substr(p, comma == std::string::npos ? std::string::npos : comma - p))));
				if (comma == std::string::npos) break;
				p = comma + 1;
			}
			auto has = [&](const char *n) { return std::find(names.begin(), names.end(), n) != names.end(); };
			if (has("time") && has("artist") && has("track")) {
				columns = names;
				headerEnd = end;
				break;
			}
			start = end + 1;
		}
		if (headerEnd == std::string::npos) {
			result.ok = false;
			result.error = "No header row with Time, Artist and Track columns was found.";
			return result;
		}
		auto column = [&](const char *n) -> long {
			auto it = std::find(columns.begin(), columns.end(), n);
			return it == columns.end() ? -1 : (long)(it - columns.begin());
		};
		const long timeCol = column("time"), artistCol = column("artist"), trackCol = column("track"),
			albumCol = column("album");
		const long needed = (std::max)({timeCol, artistCol, trackCol});

		const std::string body = headerEnd < csv.size() ? csv.substr(headerEnd + 1) : std::string();
		for (const auto &row : parseCsvRows(body)) {
			if (row.size() == 1 && row[0].find_first_not_of(" \t") == std::string::npos) continue;	// blank
			if ((long)row.size() <= needed) { result.skipped++; continue; }
			ImportedListen listen;
			const std::string &timeText = row[timeCol];
			char *endp = nullptr;
			const long long t = std::strtoll(timeText.c_str(), &endp, 10);
			if (timeText.empty() || endp == timeText.c_str() || *endp != '\0') { result.skipped++; continue; }
			listen.time = (int64_t)t;
			listen.artist = row[artistCol];
			listen.title = row[trackCol];
			if (albumCol >= 0 && albumCol < (long)row.size()) listen.album = row[albumCol];
			addIfValid(result, std::move(listen), nowUnix);
		}
		return result;
	}

	std::string normalizeMatchText(const std::string &text) {
		auto isSeparator = [](unsigned char c) {
			return c == ' ' || c == '\t' || (c < 0x80 && std::ispunct(c) && c != '&' && c != '(' && c != ')');
		};
		const bool hasContent = std::any_of(text.begin(), text.end(),
			[&](char c) { return !isSeparator((unsigned char)c); });
		std::string out;
		if (!hasContent) {
			out = text;
		} else {
			bool pendingSpace = false;
			for (char ch : text) {
				const unsigned char c = (unsigned char)ch;
				if (isSeparator(c)) {
					pendingSpace = !out.empty();
				} else {
					if (pendingSpace) out += ' ';
					pendingSpace = false;
					out += ch;
				}
			}
		}
		return lowerAscii(out);
	}

	std::vector<int64_t> mergeRecordedPlays(const std::vector<int64_t> &importedPlays,
		const std::vector<int64_t> &storedScrobbles, const std::vector<int64_t> &storedFoobarPlays,
		int64_t durationSeconds)
	{
		// Listens reported by services, as start times. On equal times imported sorts last, so it
		// is the one kept.
		struct ServiceListen { int64_t time; bool imported; };
		std::vector<ServiceListen> service;
		service.reserve(importedPlays.size() + storedScrobbles.size());
		for (int64_t t : storedScrobbles) service.push_back({t - exporter::kStoredScrobbleOffsetSeconds, false});
		for (int64_t t : importedPlays) service.push_back({t, true});
		std::sort(service.begin(), service.end(), [](const ServiceListen &a, const ServiceListen &b) {
			return a.time != b.time ? a.time < b.time : (!a.imported && b.imported);
		});

		// Step 1: collapse each chain of near-duplicates to one listen.
		std::vector<int64_t> listens;
		bool keptImported = false;
		int64_t previous = 0;
		for (size_t i = 0; i < service.size(); i++) {
			const ServiceListen &l = service[i];
			const int64_t gap = l.time - previous;
			const bool duplicate = i > 0 && gap <= exporter::kDuplicateScrobbleGapSeconds &&
				(durationSeconds <= 0 || gap < durationSeconds);
			previous = l.time;
			if (!duplicate) {
				listens.push_back(l.time);
				keptImported = l.imported;
			} else if (l.imported || !keptImported) {
				listens.back() = l.time;	// latest imported play, else latest scrobble
				keptImported = keptImported || l.imported;
			}
		}

		// Step 2: foobar2000 plays at their start times, absorbed by the listens they belong to.
		// The listens are already collapsed, so collectPlays' own scrobble collapsing keeps them all.
		const int64_t offset = exporter::foobarPlayStartOffset(durationSeconds);
		std::vector<int64_t> foobar;
		foobar.reserve(storedFoobarPlays.size());
		for (int64_t t : storedFoobarPlays) foobar.push_back(t - offset);
		return exporter::collectPlays(std::move(foobar), std::move(listens), true, true, durationSeconds,
			exporter::DateRange());
	}

	size_t mergeTimes(std::vector<int64_t> &existing, std::vector<int64_t> incoming) {
		std::sort(incoming.begin(), incoming.end());
		incoming.erase(std::unique(incoming.begin(), incoming.end()), incoming.end());
		std::vector<int64_t> merged;
		merged.reserve(existing.size() + incoming.size());
		std::set_union(existing.begin(), existing.end(), incoming.begin(), incoming.end(), std::back_inserter(merged));
		const size_t added = merged.size() - existing.size();
		existing.swap(merged);
		return added;
	}

} // namespace importer
} // namespace foo_enhanced_playcount
