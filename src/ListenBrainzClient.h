#pragma once
// HTTP access to the ListenBrainz API. Requests are serialized process-wide, spaced at least one
// second apart, and paused while ListenBrainz's rate limit is exhausted.
#include "ListenBrainzSync.h"
#include <string>

namespace foo_enhanced_playcount {
namespace listenbrainz {

	enum class FetchStatus {
		Ok,
		UserNotFound,	// HTTP 404
		RateLimited,	// HTTP 429, or paused for longer than we're willing to wait
		Failed,			// network error, other HTTP error, or an unreadable response
	};

	struct FetchResult {
		FetchStatus status = FetchStatus::Failed;
		ListensPage page;		// valid when status == Ok
		std::string error;		// description when status != Ok
	};

	// GETs /1/user/{username}/listens with the request's parameters. Blocks for the request
	// spacing and short rate-limit pauses. Any thread except the main thread; throws
	// exception_aborted if `abort` is set.
	FetchResult fetchListens(const std::string &username, const Request &request, abort_callback &abort);

	// While requests are paused by a rate limit: the Unix time they resume. Otherwise 0.
	int64_t rateLimitedUntil();

} // namespace listenbrainz
} // namespace foo_enhanced_playcount
