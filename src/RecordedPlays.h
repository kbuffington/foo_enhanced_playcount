#pragma once
// Per-track "recorded plays": every known listen of a track, as Unix start times (UTC), stored in
// their own metadb index (guid_foo_enhanced_playcount_recorded_index). The index is pinned to the
// same key as the main index, so a track's hash is the same in both.
#include <cstdint>
#include <vector>

namespace foo_enhanced_playcount {

	// Sorted, unique play times; empty if the track has none.
	std::vector<int64_t> getRecordedPlays(metadb_index_hash hash);

	// Replaces the track's recorded plays (sorted and deduplicated first). Empty clears them.
	void setRecordedPlays(metadb_index_hash hash, std::vector<int64_t> times);

	// Adds plays not already recorded (to the second); returns how many were added.
	size_t addRecordedPlays(metadb_index_hash hash, const std::vector<int64_t> &times);

} // namespace foo_enhanced_playcount
