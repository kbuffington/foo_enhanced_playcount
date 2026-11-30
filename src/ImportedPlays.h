#pragma once
// Per-track "imported plays": every known listen of a track, as Unix start times (UTC), stored in
// their own metadb index (guid_foo_enhanced_playcount_imported_index). The index is pinned to the
// same key as the main index, so a track's hash is the same in both.
#include <cstdint>
#include <vector>

namespace foo_enhanced_playcount {

	// Sorted, unique play times; empty if the track has none.
	std::vector<int64_t> getImportedPlays(metadb_index_hash hash);

	// Replaces the track's imported plays (sorted and deduplicated first). Empty clears them.
	void setImportedPlays(metadb_index_hash hash, std::vector<int64_t> times);

	// Adds plays not already recorded (to the second); returns how many were added.
	size_t addImportedPlays(metadb_index_hash hash, const std::vector<int64_t> &times);

	// Clears the imported plays of the given tracks (foobar2000 plays and last.fm scrobbles are
	// stored separately and untouched) and refreshes their display. Main thread.
	void ClearImportedPlays(metadb_handle_list_cref items);

} // namespace foo_enhanced_playcount
