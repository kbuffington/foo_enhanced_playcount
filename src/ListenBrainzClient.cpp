#include "stdafx.h"
#include "ListenBrainzClient.h"
#include "globals.h"
#include <algorithm>
#include <atomic>
#include <mutex>

namespace foo_enhanced_playcount {
namespace listenbrainz {

namespace {

	const char kApiBase[] = "https://api.listenbrainz.org/1/user/";
	const char kUserAgent[] = COMPONENT_NAME "/" COMPONENT_VERSION " ( https://github.com/kbuffington/foo_enhanced_playcount )";
	const uint64_t kMinSpacingMs = 1000;
	const int64_t kMaxWaitSeconds = 60;			// longer pauses fail the request instead of blocking
	const int64_t kDefaultRateLimitPause = 10;	// when a 429 doesn't say how long to wait

	std::mutex g_requestMutex;			// serializes requests; guards the members below
	uint64_t g_lastRequestTick = 0;		// GetTickCount64() of the last request; 0 = none yet
	std::atomic<int64_t> g_pausedUntil{0};	// Unix seconds; 0 = not paused

	int64_t nowUnix() {
		return (int64_t)pfc::fileTimeWtoU(filetimestamp_from_system_timer());
	}

	int64_t headerInt(http_reply::ptr &reply, const char *name, int64_t fallback) {
		pfc::string8 value;
		if (!reply.is_valid() || !reply->get_http_header(name, value) || value.is_empty()) return fallback;
		char *end = nullptr;
		const long long v = strtoll(value.c_str(), &end, 10);
		return end && end != value.c_str() ? (int64_t)v : fallback;
	}

	void pauseFor(int64_t seconds) {
		g_pausedUntil = nowUnix() + std::max<int64_t>(seconds, 1);
	}

} // namespace

	int64_t rateLimitedUntil() {
		const int64_t until = g_pausedUntil;
		return until > nowUnix() ? until : 0;
	}

	FetchResult fetchListens(const std::string &username, const Request &request, abort_callback &abort) {
		std::lock_guard<std::mutex> lock(g_requestMutex);
		FetchResult result;

		// Rate-limit pause: wait if it's short, else give up this sync.
		const int64_t until = rateLimitedUntil();
		if (until) {
			const int64_t wait = until - nowUnix();
			if (wait > kMaxWaitSeconds) {
				result.status = FetchStatus::RateLimited;
				result.error = "Rate limited by ListenBrainz";
				return result;
			}
			if (wait > 0) abort.sleep((double)wait);
		}
		// Spacing between requests.
		if (g_lastRequestTick) {
			const uint64_t elapsed = GetTickCount64() - g_lastRequestTick;
			if (elapsed < kMinSpacingMs) abort.sleep((kMinSpacingMs - elapsed) / 1000.0);
		}

		const std::string url = kApiBase + encodePathSegment(username) + "/listens?" + queryString(request);
		FB2K_console_formatter() << COMPONENT_NAME ": ListenBrainz: GET " << url.c_str();

		pfc::string8 body, statusLine;
		http_reply::ptr reply;
		try {
			auto http = http_client::get()->create_request("GET");
			http->add_header("User-Agent", kUserAgent);
			http->add_header("Accept", "application/json");
			g_lastRequestTick = GetTickCount64();
			file::ptr response = http->run_ex(url.c_str(), abort);
			response->service_query_t(reply);
			if (reply.is_valid()) reply->get_status(statusLine);
			response->read_string_raw(body, abort);
		}
		catch (exception_aborted const &) {
			throw;
		}
		catch (std::exception const &e) {
			result.status = FetchStatus::Failed;
			result.error = e.what();
			FB2K_console_formatter() << COMPONENT_NAME ": ListenBrainz: request failed: " << e.what();
			return result;
		}
		g_lastRequestTick = GetTickCount64();

		// Honour the rate limit before it's exhausted.
		const int64_t remaining = headerInt(reply, "X-RateLimit-Remaining", -1);
		const int64_t resetIn = headerInt(reply, "X-RateLimit-Reset-In", -1);
		if (remaining == 0 && resetIn > 0) pauseFor(resetIn);

		const int status = statusLine.is_empty() ? 200 : parseHttpStatus(statusLine.c_str());
		const std::string bodyText(body.c_str(), body.get_length());
		if (status == 429) {
			pauseFor(resetIn > 0 ? resetIn : kDefaultRateLimitPause);
			result.status = FetchStatus::RateLimited;
			result.error = "Rate limited by ListenBrainz";
		} else if (status == 404) {
			result.status = FetchStatus::UserNotFound;
			const std::string msg = parseErrorMessage(bodyText);
			result.error = msg.empty() ? "User not found" : msg;
		} else if (status < 200 || status >= 300) {
			result.status = FetchStatus::Failed;
			const std::string msg = parseErrorMessage(bodyText);
			result.error = "HTTP " + std::string(statusLine.c_str()) + (msg.empty() ? "" : ": " + msg);
		} else {
			result.page = parseListensPayload(bodyText, nowUnix());
			if (result.page.ok) {
				result.status = FetchStatus::Ok;
			} else {
				result.status = FetchStatus::Failed;
				result.error = result.page.error;
			}
		}
		if (result.status == FetchStatus::Ok) {
			FB2K_console_formatter() << COMPONENT_NAME ": ListenBrainz: received " << result.page.received << " listens";
		} else {
			FB2K_console_formatter() << COMPONENT_NAME ": ListenBrainz: " << result.error.c_str();
		}
		return result;
	}

} // namespace listenbrainz
} // namespace foo_enhanced_playcount
