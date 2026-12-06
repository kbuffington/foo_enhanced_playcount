#include "ListenBrainzSync.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include "rapidjson/document.h"

namespace foo_enhanced_playcount {
namespace listenbrainz {

namespace {

	// listened_at of a listen object (int or float), if it has one.
	bool listenedAt(const rapidjson::Value &listen, int64_t &out) {
		if (!listen.IsObject()) return false;
		auto it = listen.FindMember("listened_at");
		if (it == listen.MemberEnd()) return false;
		if (it->value.IsInt64()) {
			out = it->value.GetInt64();
			return true;
		}
		if (it->value.IsNumber()) {
			const double d = it->value.GetDouble();
			if (!std::isfinite(d) || d < -9.0e15 || d > 9.0e15) return false;
			out = (int64_t)std::llround(d);
			return true;
		}
		return false;
	}

	// Appends the listens newer than `after` to `out`.
	void appendNewer(std::vector<importer::ImportedListen> &out, const ListensPage &page, int64_t after) {
		for (const auto &listen : page.listens) {
			if (listen.time > after) out.push_back(listen);
		}
	}

	std::string lowerAscii(std::string s) {
		for (char &c : s) c = (char)std::tolower((unsigned char)c);
		return s;
	}

} // namespace

	ListensPage parseListensPayload(const std::string &json, int64_t nowUnix) {
		ListensPage page;
		rapidjson::Document d;
		d.Parse(json.c_str(), json.size());
		const rapidjson::Value *listens = nullptr;
		if (!d.HasParseError() && d.IsObject()) {
			auto payload = d.FindMember("payload");
			if (payload != d.MemberEnd() && payload->value.IsObject()) {
				auto it = payload->value.FindMember("listens");
				if (it != payload->value.MemberEnd() && it->value.IsArray()) listens = &it->value;
			}
		}
		if (!listens) {
			page.ok = false;
			page.error = d.HasParseError() ? "The response is not valid JSON." : "The response has no payload.listens.";
			return page;
		}
		for (const auto &item : listens->GetArray()) {
			page.received++;
			int64_t t;
			if (listenedAt(item, t)) {
				if (!page.newest || t > page.newest) page.newest = t;
				if (!page.oldest || t < page.oldest) page.oldest = t;
			}
			importer::ImportedListen listen;
			if (importer::readListenBrainzListen(item, listen) && importer::isValidListen(listen, nowUnix)) {
				page.listens.push_back(std::move(listen));
			} else {
				page.skipped++;
			}
		}
		return page;
	}

	int parseHttpStatus(const std::string &statusLine) {
		size_t i = 0;
		if (statusLine.compare(0, 5, "HTTP/") == 0) {
			i = statusLine.find(' ');
			if (i == std::string::npos) return 0;
		}
		i = statusLine.find_first_not_of(' ', i);
		if (i == std::string::npos || i + 3 > statusLine.size()) return 0;
		int code = 0;
		for (size_t k = i; k < i + 3; k++) {
			if (!std::isdigit((unsigned char)statusLine[k])) return 0;
			code = code * 10 + (statusLine[k] - '0');
		}
		if (i + 3 < statusLine.size() && std::isdigit((unsigned char)statusLine[i + 3])) return 0;
		return code;
	}

	std::string parseErrorMessage(const std::string &json) {
		rapidjson::Document d;
		d.Parse(json.c_str(), json.size());
		if (d.HasParseError() || !d.IsObject()) return std::string();
		auto it = d.FindMember("error");
		if (it == d.MemberEnd() || !it->value.IsString()) return std::string();
		return std::string(it->value.GetString(), it->value.GetStringLength());
	}

	std::string queryString(const Request &request) {
		std::string q = "count=" + std::to_string(request.count);
		if (request.minTs) q += "&min_ts=" + std::to_string(request.minTs);
		if (request.maxTs) q += "&max_ts=" + std::to_string(request.maxTs);
		return q;
	}

	std::string encodePathSegment(const std::string &text) {
		static const char hex[] = "0123456789ABCDEF";
		std::string out;
		for (unsigned char c : text) {
			if (std::isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') {
				out += (char)c;
			} else {
				out += '%';
				out += hex[c >> 4];
				out += hex[c & 15];
			}
		}
		return out;
	}

	NewListensSync::NewListensSync(const SyncState &state)
		: m_start(state)
		, m_result(state)
		, m_phase(state.newestSynced ? Phase::MinTs : Phase::First)
	{
		if (m_phase == Phase::MinTs) m_next.minTs = state.newestSynced;
	}

	std::vector<importer::ImportedListen> NewListensSync::applyPage(const ListensPage &page) {
		std::vector<importer::ImportedListen> stored;
		if (m_done) return stored;
		m_pages++;
		m_newestReceived = std::max(m_newestReceived, page.newest);

		if (m_phase == Phase::First) {
			stored = page.listens;
			if (page.received) {
				m_result.newestSynced = page.newest;
				m_result.historyPosition = page.oldest;
			}
			m_result.historyComplete = !page.full();
			m_done = true;
			return stored;
		}

		const int64_t after = m_start.newestSynced;
		appendNewer(stored, page, after);
		bool finished;
		if (m_phase == Phase::MinTs) {
			// A full min_ts page may be either end of the range: walk down from the newest listen.
			finished = !page.full();
			m_phase = Phase::TopDown;
			m_next = Request();
		} else {
			finished = !page.full() || page.oldest <= after;
			m_next = Request();
			m_next.maxTs = page.oldest;
		}
		if (!finished && m_pages >= kMaxSyncPages) {
			m_hitPageCap = true;
			finished = true;
		}
		if (finished) {
			m_done = true;
			m_result.newestSynced = std::max(after, m_newestReceived);
		}
		return stored;
	}

	SyncState NewListensSync::state() const {
		return m_done ? m_result : m_start;
	}

	bool historyPageAvailable(const SyncState &state) {
		return state.newestSynced != 0 && !state.historyComplete;
	}

	Request historyRequest(const SyncState &state) {
		Request r;
		r.maxTs = state.historyPosition ? state.historyPosition : state.newestSynced + 1;
		return r;
	}

	std::vector<importer::ImportedListen> applyHistoryPage(SyncState &state, const ListensPage &page) {
		// An empty page is the end of the history. So is one that doesn't get older than the
		// requested position (no usable timestamps, or max_ts ignored), rather than repeating it.
		const int64_t requested = historyRequest(state).maxTs;
		if (!page.received || !page.oldest || page.oldest >= requested) {
			state.historyComplete = true;
			return page.received ? page.listens : std::vector<importer::ImportedListen>();
		}
		state.historyPosition = page.oldest;
		return page.listens;
	}

	std::string trimUsername(const std::string &name) {
		const size_t b = name.find_first_not_of(" \t\r\n");
		if (b == std::string::npos) return std::string();
		const size_t e = name.find_last_not_of(" \t\r\n");
		return name.substr(b, e - b + 1);
	}

	bool sameUsername(const std::string &a, const std::string &b) {
		return lowerAscii(trimUsername(a)) == lowerAscii(trimUsername(b));
	}

	SyncState stateForUsername(const SyncState &state, const std::string &oldName, const std::string &newName) {
		return sameUsername(oldName, newName) ? state : SyncState();
	}

} // namespace listenbrainz
} // namespace foo_enhanced_playcount
